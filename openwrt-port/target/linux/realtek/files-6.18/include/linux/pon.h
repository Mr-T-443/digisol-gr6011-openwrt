/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Minimal PON optics interface header (extracted from open-dfp-34x-2c
 * include/linux/pon.h) for Semtech GN25L95 hwmon bring-up.
 */

#ifndef _LINUX_PON_H
#define _LINUX_PON_H

#include <linux/errno.h>
#include <linux/list.h>
#include <linux/types.h>

struct device;
struct fwnode_handle;
struct pon_optics;

struct pon_optics_ops {
	int (*tx_disable)(struct pon_optics *optics, bool disable);
	int (*start)(struct pon_optics *optics);
	int (*set_power_level)(struct pon_optics *optics, unsigned int mode,
			       bool measure, unsigned int *now);
};

struct pon_optics {
	struct device *dev;
	const struct pon_optics_ops *ops;
	struct list_head list;
};

static inline int pon_optics_tx_disable(struct pon_optics *optics, bool disable)
{
	return optics ? optics->ops->tx_disable(optics, disable) : 0;
}

static inline int pon_optics_start(struct pon_optics *optics)
{
	return optics && optics->ops->start ? optics->ops->start(optics) : 0;
}

static inline int pon_optics_set_power_level(struct pon_optics *optics,
					     unsigned int mode, bool measure,
					     unsigned int *now)
{
	if (!optics || !optics->ops->set_power_level) {
		*now = 0;
		return mode ? -EOPNOTSUPP : 0;
	}
	return optics->ops->set_power_level(optics, mode, measure, now);
}

#if IS_ENABLED(CONFIG_PON)
int devm_pon_optics_register(struct device *dev, struct pon_optics *optics);
struct pon_optics *devm_pon_optics_get(struct device *consumer,
				       struct fwnode_handle *fwnode);
#else
static inline int devm_pon_optics_register(struct device *dev,
					   struct pon_optics *optics)
{
	return -EOPNOTSUPP;
}

static inline struct pon_optics *devm_pon_optics_get(struct device *consumer,
						     struct fwnode_handle *fwnode)
{
	return fwnode ? ERR_PTR(-EOPNOTSUPP) : NULL;
}
#endif

#endif /* _LINUX_PON_H */
