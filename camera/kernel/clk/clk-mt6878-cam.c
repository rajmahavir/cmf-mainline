// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (c) 2023 MediaTek Inc.
 * Gate tables from NothingOSS a190c766b45d,
 * drivers/clk/mediatek/clk-mt6878-cam.c:23–82 and 112–151.
 */
#include <dt-bindings/clock/mediatek,mt6878-clock.h>
#include <linux/clk-provider.h>
#include <linux/io.h>
#include <linux/iopoll.h>
#include <linux/mfd/syscon.h>
#include <linux/module.h>
#include <linux/of_clk.h>
#include <linux/platform_device.h>
#include <linux/pm_runtime.h>
#include <linux/regmap.h>
#include <linux/slab.h>
#include <linux/clk/mt6878-cam-vcore-gate.h>

#define CAM_MAIN_PWR_CON 0x0e48
#define CAM_RAWA_PWR_CON 0x0e50
#define CAM_VCORE_PWR_CON 0x0e5c
#define CAM_MAIN_READY (BIT(0) | BIT(2) | BIT(3) | BIT(30) | BIT(31))
#define CAM_MAIN_INACCESSIBLE (BIT(1) | BIT(4))
#define CAM_GATE_STATUS 0x0
#define CAM_GATE_SET 0x4
#define CAM_GATE_CLEAR 0x8
#define CAM_GATE_GROUP1 0x4c

enum mt6878_cam_bank {
	CAM_BANK_MAIN,
	CAM_BANK_RAWA,
	CAM_BANK_YUVA,
	CAM_BANK_COUNT,
};

struct mt6878_cam_gate_desc {
	const char *name;
	const char *parent;
	u8 bit;
	u8 bank_offset;
	enum mt6878_cam_bank bank;
};

struct mt6878_cam_clock_data {
	const struct mt6878_cam_gate_desc *gates;
	unsigned int count;
	bool vcore;
};

struct mt6878_cam_gate {
	struct clk_hw hw;
	struct device *dev;
	struct regmap *spm;
	void __iomem *base;
	u32 mask;
	u32 pwr_con;
	spinlock_t lock;
};

static const struct mt6878_cam_gate_desc mt6878_cam_main_gates[CLK_CAM_MAIN_STAGE104_NR_CLK] = {
	[CLK_CAM_MAIN_LARB13] = { "cam_m_larb13", "cam_ck", 0, 0 },
	[CLK_CAM_MAIN_LARB14] = { "cam_m_larb14", "cam_ck", 1, 0 },
	[CLK_CAM_MAIN_LARB29] = { "cam_m_larb29", "cam_ck", 3, 0 },
	[CLK_CAM_MAIN_CAM] = { "cam_m_cam", "cam_ck", 4, 0 },
	[CLK_CAM_MAIN_CAM_SUBA] = { "cam_m_cam_suba", "cam_ck", 5, 0 },
	[CLK_CAM_MAIN_CAM_MRAW] = { "cam_m_cam_mraw", "cam_ck", 8, 0 },
	[CLK_CAM_MAIN_CAMTG] = { "cam_m_camtg", "camtm_ck", 9, 0 },
	[CLK_CAM_MAIN_SENINF] = { "cam_m_seninf", "cam_ck", 10, 0 },
	[CLK_CAM_MAIN_CAMSV_TOP] = { "cam_m_camsv", "cam_ck", 11, 0 },
	[CLK_CAM_MAIN_CAMSV_E_CON_1] = { "cam_m_camsv_e_con_1", "cam_ck", 4, CAM_GATE_GROUP1 },
	[CLK_CAM_MAIN_CAM2MM0_GALS] = { "cam_m_cam2mm0_gals", "cam_ck", 16, 0 },
	[CLK_CAM_MAIN_CAM2MM1_GALS] = { "cam_m_cam2mm1_gals", "cam_ck", 17, 0 },
	/* NothingOSS mt6878: RAWA GALS are also required for LARB16 and genpd. */
	[CLK_CAM_MAIN_RAWA_LARBX] = { "cam_ra_larbx", "cam_ck", 0, 0, CAM_BANK_RAWA },
	[CLK_CAM_MAIN_RAWA_CAM] = { "cam_ra_cam", "cam_ck", 1, 0, CAM_BANK_RAWA },
	[CLK_CAM_MAIN_RAWA_CAMTG] = { "cam_ra_camtg", "cam_ck", 2, 0, CAM_BANK_RAWA },
	[CLK_CAM_MAIN_RAWA_RAW2MM_GALS] = { "cam_ra_raw2mm_gals", "cam_ck", 3, 0, CAM_BANK_RAWA },
	[CLK_CAM_MAIN_RAWA_YUV2RAW2MM_GALS] = { "cam_ra_yuv2raw2mm", "cam_ck", 4, 0, CAM_BANK_RAWA },
	[CLK_CAM_MAIN_YUVA_LARBX] = { "cam_ya_larbx", "cam_ck", 0, 0, CAM_BANK_YUVA },
	/* NothingOSS mt6878 cam_ya_clks: CAM bit 1 and CAMTG bit 2 on top_cam_ck. */
	[CLK_CAM_MAIN_YUVA_CAM] = { "cam_ya_cam", "cam_ck", 1, 0, CAM_BANK_YUVA },
	[CLK_CAM_MAIN_YUVA_CAMTG] = { "cam_ya_camtg", "cam_ck", 2, 0, CAM_BANK_YUVA },
};

static const struct mt6878_cam_gate_desc mt6878_cam_mraw_gates[CLK_CAM_MR_NR_CLK] = {
	[CLK_CAM_MR_LARBX] = { "cam_mr_larbx", "cam_ck", 0, 0 },
	[CLK_CAM_MR_GALS] = { "cam_mr_gals", "cam_ck", 1, 0 },
};

static const struct mt6878_cam_gate_desc mt6878_cam_vcore_gates[CLK_CAM_VCORE_STAGE104_NR_CLK] = {
	[CLK_CAM_VCORE_MM0_DIS] = { "cam_vcore_mm0_dis", "cam_ck", 1, 0x2c },
};

static const struct mt6878_cam_clock_data mt6878_cam_main_data = {
	.gates = mt6878_cam_main_gates,
	.count = ARRAY_SIZE(mt6878_cam_main_gates),
};

static const struct mt6878_cam_clock_data mt6878_cam_mraw_data = {
	.gates = mt6878_cam_mraw_gates,
	.count = ARRAY_SIZE(mt6878_cam_mraw_gates),
};

static const struct mt6878_cam_clock_data mt6878_cam_vcore_data = {
	.gates = mt6878_cam_vcore_gates,
	.count = ARRAY_SIZE(mt6878_cam_vcore_gates),
	.vcore = true,
};

static int mt6878_cam_gate_check_power(struct mt6878_cam_gate *gate)
{
	unsigned int val;
	int ret;

	ret = regmap_read(gate->spm, gate->pwr_con, &val);
	if (ret)
		return ret;
	if ((val & (CAM_MAIN_READY | CAM_MAIN_INACCESSIBLE)) != CAM_MAIN_READY)
		return -EHOSTDOWN;
	return 0;
}

static int mt6878_cam_gate_prepare(struct clk_hw *hw)
{
	struct mt6878_cam_gate *gate = container_of(hw, struct mt6878_cam_gate, hw);
	u32 val;
	int ret;

	ret = mt6878_cam_gate_check_power(gate);
	if (ret)
		return ret;
	writel(gate->mask, gate->base + CAM_GATE_CLEAR);
	ret = readl_poll_timeout(gate->base + CAM_GATE_STATUS, val, !(val & gate->mask), 2, 200);
	if (ret)
		writel(gate->mask, gate->base + CAM_GATE_SET);
	return ret;
}

static void mt6878_cam_gate_unprepare(struct clk_hw *hw)
{
	struct mt6878_cam_gate *gate = container_of(hw, struct mt6878_cam_gate, hw);
	u32 val;
	int ret;

	ret = mt6878_cam_gate_check_power(gate);
	if (!ret) {
		writel(gate->mask, gate->base + CAM_GATE_SET);
		ret = readl_poll_timeout(gate->base + CAM_GATE_STATUS, val,
					 val & gate->mask, 2, 200);
	}
	if (ret)
		dev_err(gate->dev, "%s: failed to close camera gate: %d\n", clk_hw_get_name(hw), ret);
}

/* Do not read the gate bank from a clock dump or from disable-unused. */
static const struct clk_ops mt6878_cam_gate_ops = {
	.prepare = mt6878_cam_gate_prepare,
	.unprepare = mt6878_cam_gate_unprepare,
};

/* CAM_VCORE_MM0_DIS is a no-set/clear gate: bit 1 set means enabled. */
static int mt6878_cam_vcore_prepare(struct clk_hw *hw)
{
	struct mt6878_cam_gate *gate = container_of(hw, struct mt6878_cam_gate, hw);

	return mt6878_cam_vcore_update(gate->base, gate->mask, &gate->lock,
					mt6878_cam_gate_check_power(gate), true);
}

static void mt6878_cam_vcore_unprepare(struct clk_hw *hw)
{
	struct mt6878_cam_gate *gate = container_of(hw, struct mt6878_cam_gate, hw);
	int ret;

	ret = mt6878_cam_vcore_update(gate->base, gate->mask, &gate->lock,
					mt6878_cam_gate_check_power(gate), false);
	if (ret)
		dev_err(gate->dev, "%s: failed to close CAM_VCORE gate: %d\n",
			clk_hw_get_name(hw), ret);
}

/* No is_enabled callback: neither clock dumps nor disable-unused read the bank. */
static const struct clk_ops mt6878_cam_vcore_ops = {
	.prepare = mt6878_cam_vcore_prepare,
	.unprepare = mt6878_cam_vcore_unprepare,
};

static int mt6878_cam_clock_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	const struct mt6878_cam_clock_data *match = device_get_match_data(dev);
	struct clk_hw_onecell_data *clocks;
	struct mt6878_cam_gate *gates;
	struct regmap *spm;
	void __iomem *bases[CAM_BANK_COUNT] = {};
	unsigned int i, count;
	int ret;

	if (!match)
		return -ENODEV;
	spm = syscon_regmap_lookup_by_phandle(dev->of_node, "mediatek,spm");
	if (IS_ERR(spm))
		return dev_err_probe(dev, PTR_ERR(spm), "missing SPM status regmap\n");
	bases[CAM_BANK_MAIN] = devm_platform_ioremap_resource(pdev, 0);
	if (IS_ERR(bases[CAM_BANK_MAIN]))
		return PTR_ERR(bases[CAM_BANK_MAIN]);

	count = match->count;
	if (match == &mt6878_cam_main_data) {
		count = CLK_CAM_M_NR_CLK;
		if (platform_get_resource_byname(pdev, IORESOURCE_MEM, "rawa")) {
			bases[CAM_BANK_RAWA] = devm_platform_ioremap_resource_byname(pdev, "rawa");
			bases[CAM_BANK_YUVA] = devm_platform_ioremap_resource_byname(pdev, "yuva");
			if (IS_ERR(bases[CAM_BANK_RAWA]) || IS_ERR(bases[CAM_BANK_YUVA]))
				return dev_err_probe(dev, -ENODEV, "incomplete RAWA clock resources\n");
			count = match->count;
		}
	}

	clocks = devm_kzalloc(dev, struct_size(clocks, hws, count), GFP_KERNEL);
	gates = devm_kcalloc(dev, count, sizeof(*gates), GFP_KERNEL);
	if (!clocks || !gates)
		return -ENOMEM;
	clocks->num = count;
	/* The provider's genpd attachment powers CAM_VCORE for probe. Make it
	 * runtime managed so the domain can return to off before any lease. */
	if (match->vcore) {
		ret = devm_pm_runtime_enable(dev);
		if (ret)
			return ret;
		ret = pm_runtime_resume_and_get(dev);
		if (ret)
			return ret;
	}

	for (i = 0; i < count; i++) {
		const struct mt6878_cam_gate_desc *desc = &match->gates[i];
		struct clk_init_data init = {
			.name = desc->name,
			.ops = match->vcore ? &mt6878_cam_vcore_ops : &mt6878_cam_gate_ops,
			.parent_names = &desc->parent,
			.num_parents = 1,
			.flags = CLK_IGNORE_UNUSED,
		};

		if (!desc->name || !bases[desc->bank]) {
			clocks->hws[i] = ERR_PTR(-ENOENT);
			continue;
		}
		gates[i].hw.init = &init;
		gates[i].dev = dev;
		gates[i].spm = spm;
		gates[i].base = bases[desc->bank] + desc->bank_offset;
		gates[i].pwr_con = match->vcore ? CAM_VCORE_PWR_CON :
				    desc->bank == CAM_BANK_MAIN ? CAM_MAIN_PWR_CON : CAM_RAWA_PWR_CON;
		gates[i].mask = BIT(desc->bit);
		spin_lock_init(&gates[i].lock);
		ret = devm_clk_hw_register(dev, &gates[i].hw);
		if (ret)
			goto put_runtime;
		clocks->hws[i] = &gates[i].hw;
	}
	ret = devm_of_clk_add_hw_provider(dev, of_clk_hw_onecell_get, clocks);
put_runtime:
	if (match->vcore) {
		int pm_ret = pm_runtime_put_sync(dev);

		if (pm_ret < 0 && !ret)
			ret = pm_ret;
	}
	return ret;
}

static const struct of_device_id mt6878_cam_clock_match[] = {
	{ .compatible = "mediatek,mt6878-camsys-main", .data = &mt6878_cam_main_data },
	{ .compatible = "mediatek,mt6878-camsys-mraw", .data = &mt6878_cam_mraw_data },
	{ .compatible = "mediatek,mt6878-camsys-vcore", .data = &mt6878_cam_vcore_data },
	{ }
};
MODULE_DEVICE_TABLE(of, mt6878_cam_clock_match);

static struct platform_driver mt6878_cam_clock_driver = {
	.probe = mt6878_cam_clock_probe,
	.driver = {
		.name = "clk-mt6878-cam",
		.of_match_table = mt6878_cam_clock_match,
		.suppress_bind_attrs = true,
	},
};
module_platform_driver(mt6878_cam_clock_driver);

MODULE_DESCRIPTION("MediaTek MT6878 on-demand camera clocks");
MODULE_LICENSE("GPL");
