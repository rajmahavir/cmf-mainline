/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef CMF_AM54_PAYLOAD_H
#define CMF_AM54_PAYLOAD_H

#include <linux/cred.h>
#include <linux/fs.h>
#include <linux/sizes.h>

#define AM54_PAYLOAD_BYTES SZ_64K
#define AM54_STAGE "/root/cmf-cp12-am54"

static inline int cp12_save_private(const char *path, const void *data, size_t bytes)
{
	struct file *file;
	struct inode *inode;
	loff_t pos = 0;
	ssize_t wrote;
	int ret;

	file = filp_open(path, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0600);
	if (IS_ERR(file))
		return PTR_ERR(file);
	inode = file_inode(file);
	if (!S_ISREG(inode->i_mode) || !uid_eq(inode->i_uid, GLOBAL_ROOT_UID) ||
	    (inode->i_mode & 0777) != 0600) {
		filp_close(file, NULL);
		return -EPERM;
	}
	wrote = kernel_write(file, data, bytes, &pos);
	ret = filp_close(file, NULL);
	if (wrote != bytes)
		return wrote < 0 ? wrote : -EIO;
	return ret;
}

#endif
