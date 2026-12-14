# runs inside the FP sandbox as system: toggle panel HBM through the HAL path
echo "hbm_mode before: $(cat /sys/panel_feature/hbm_mode)"
echo 150 > /sys/panel_feature/hbm_mode && echo "wrote 150 rc=$?"
sleep 2
echo "hbm_mode on: $(cat /sys/panel_feature/hbm_mode)"
echo 0 > /sys/panel_feature/hbm_mode && echo "wrote 0 rc=$?"
echo "hbm_mode after: $(cat /sys/panel_feature/hbm_mode)"
