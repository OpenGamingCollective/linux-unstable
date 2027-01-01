// SPDX-License-Identifier: GPL-2.0-only
/*
 * LED Dynamic Lighting Class Interface
 *
 * Copyright (C) 2026 Open Gaming Collective
 * Author: Marco Scardovi <scardracs@disroot.org>
 * Author: Denis Benato <denis.benato@linux.dev>
 */

#include <linux/cleanup.h>
#include <linux/device.h>
#include <linux/hex.h>
#include <linux/init.h>
#include <linux/kernel.h>
#include <linux/led-dynamic-lighting.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/overflow.h>
#include <linux/slab.h>
#include <linux/string.h>
#include <linux/sysfs.h>

#include "leds.h"

static const char * const dl_direction_names[] = {
	[DL_DIRECTION_LEFT]			= "left",
	[DL_DIRECTION_RIGHT]			= "right",
	[DL_DIRECTION_UP]			= "up",
	[DL_DIRECTION_DOWN]			= "down",
};

static const char * const dl_power_state_names[] = {
	"boot",
	"awake",
	"sleep",
	"shutdown",
};

static const char * const dl_enabled_names[] = {
	"false",
	"true",
};

static ssize_t dl_emit_indexed_names(char *buf, const char * const *names,
				     unsigned int count, u32 mask, bool filter)
{
	ssize_t len = 0;
	unsigned int i;

	for (i = 0; i < count; i++) {
		if (!names[i])
			continue;
		if (filter && !(mask & BIT(i)))
			continue;

		len += sysfs_emit_at(buf, len, "%s ", names[i]);
	}

	if (len > 0)
		buf[len - 1] = '\n';
	else
		len = sysfs_emit(buf, "\n");

	return len;
}

static ssize_t zone_type_show(struct device *dev,
			      const struct device_attribute *attr, char *buf)
{
	struct led_classdev *cdev = dev_get_drvdata(dev);
	struct led_classdev_dynamic *ldev = lcdev_to_dldev(cdev);

	guard(mutex)(&ldev->lock);

	if (!ldev->zone_type || !*ldev->zone_type)
		return sysfs_emit(buf, "unknown\n");

	return sysfs_emit(buf, "%s\n", ldev->zone_type);
}

static const DEVICE_ATTR_RO(zone_type);

static ssize_t led_count_show(struct device *dev,
			      const struct device_attribute *attr, char *buf)
{
	struct led_classdev *cdev = dev_get_drvdata(dev);
	struct led_classdev_dynamic *ldev = lcdev_to_dldev(cdev);

	guard(mutex)(&ldev->lock);

	return sysfs_emit(buf, "%u\n", ldev->led_count);
}

static const DEVICE_ATTR_RO(led_count);

static ssize_t direct_sample_size_show(struct device *dev,
				       const struct device_attribute *attr,
				       char *buf)
{
	struct led_classdev *cdev = dev_get_drvdata(dev);
	struct led_classdev_dynamic *ldev = lcdev_to_dldev(cdev);

	guard(mutex)(&ldev->lock);

	return sysfs_emit(buf, "%u\n", ldev->direct_sample_size ?: 3);
}

static const DEVICE_ATTR_RO(direct_sample_size);

static ssize_t effect_index_show(struct device *dev,
				 const struct device_attribute *attr, char *buf)
{
	struct led_classdev *cdev = dev_get_drvdata(dev);
	struct led_classdev_dynamic *ldev = lcdev_to_dldev(cdev);

	guard(mutex)(&ldev->lock);

	return dl_emit_indexed_names(buf, ldev->effects, ldev->num_effects, 0,
				     false);
}

static const DEVICE_ATTR_RO(effect_index);

static ssize_t effect_show(struct device *dev,
			   const struct device_attribute *attr, char *buf)
{
	struct led_classdev *cdev = dev_get_drvdata(dev);
	struct led_classdev_dynamic *ldev = lcdev_to_dldev(cdev);
	const char *name;

	guard(mutex)(&ldev->lock);

	name = led_dynamic_effect_name(ldev);
	if (!name)
		return sysfs_emit(buf, "unknown\n");

	return sysfs_emit(buf, "%s\n", name);
}

static ssize_t effect_store(struct device *dev,
			    const struct device_attribute *attr,
			    const char *buf, size_t count)
{
	struct led_classdev *cdev = dev_get_drvdata(dev);
	struct led_classdev_dynamic *ldev = lcdev_to_dldev(cdev);
	int match, ret;

	if (!ldev->ops->set_effect)
		return -EOPNOTSUPP;

	match = __sysfs_match_string(ldev->effects, ldev->num_effects, buf);
	if (match < 0)
		return -EINVAL;

	guard(mutex)(&cdev->led_access);
	if (led_sysfs_is_disabled(cdev))
		return -EBUSY;

	scoped_guard(mutex, &ldev->lock) {
		ret = ldev->ops->set_effect(ldev, match);
		if (ret < 0)
			return ret;

		ldev->current_effect = match;
	}

	led_trigger_remove(cdev);
	return count;
}

static const DEVICE_ATTR_RW(effect);

static ssize_t enabled_show(struct device *dev,
			    const struct device_attribute *attr, char *buf)
{
	struct led_classdev *cdev = dev_get_drvdata(dev);
	struct led_classdev_dynamic *ldev = lcdev_to_dldev(cdev);

	guard(mutex)(&ldev->lock);

	return sysfs_emit(buf, "%s\n", ldev->enabled ? "true" : "false");
}

static ssize_t enabled_store(struct device *dev,
			     const struct device_attribute *attr,
			     const char *buf, size_t count)
{
	struct led_classdev *cdev = dev_get_drvdata(dev);
	struct led_classdev_dynamic *ldev = lcdev_to_dldev(cdev);
	int match, ret;

	if (!ldev->ops->set_enabled)
		return -EOPNOTSUPP;

	match = sysfs_match_string(dl_enabled_names, buf);
	if (match < 0)
		return -EINVAL;

	guard(mutex)(&cdev->led_access);
	if (led_sysfs_is_disabled(cdev))
		return -EBUSY;

	scoped_guard(mutex, &ldev->lock) {
		ret = ldev->ops->set_enabled(ldev, match);
		if (ret < 0)
			return ret;

		ldev->enabled = !!match;
	}

	led_trigger_remove(cdev);
	return count;
}

static const DEVICE_ATTR_RW(enabled);

static ssize_t enabled_index_show(struct device *dev,
				  const struct device_attribute *attr,
				  char *buf)
{
	return sysfs_emit(buf, "false true\n");
}

static const DEVICE_ATTR_RO(enabled_index);

static ssize_t speed_show(struct device *dev,
			  const struct device_attribute *attr, char *buf)
{
	struct led_classdev *cdev = dev_get_drvdata(dev);
	struct led_classdev_dynamic *ldev = lcdev_to_dldev(cdev);

	guard(mutex)(&ldev->lock);

	return sysfs_emit(buf, "%u\n", ldev->speed);
}

static ssize_t speed_range_show(struct device *dev,
				const struct device_attribute *attr, char *buf)
{
	struct led_classdev *cdev = dev_get_drvdata(dev);
	struct led_classdev_dynamic *ldev = lcdev_to_dldev(cdev);

	guard(mutex)(&ldev->lock);

	return sysfs_emit(buf, "%u-%u\n", ldev->speed_min, ldev->speed_max);
}

static const DEVICE_ATTR_RO(speed_range);

static ssize_t speed_store(struct device *dev,
			   const struct device_attribute *attr,
			   const char *buf, size_t count)
{
	struct led_classdev *cdev = dev_get_drvdata(dev);
	struct led_classdev_dynamic *ldev = lcdev_to_dldev(cdev);
	unsigned int speed;
	int ret;

	if (!ldev->ops->set_speed)
		return -EOPNOTSUPP;

	ret = kstrtouint(buf, 10, &speed);
	if (ret)
		return ret;

	if (speed < ldev->speed_min || speed > ldev->speed_max)
		return -EINVAL;

	guard(mutex)(&cdev->led_access);
	if (led_sysfs_is_disabled(cdev))
		return -EBUSY;

	scoped_guard(mutex, &ldev->lock) {
		ret = ldev->ops->set_speed(ldev, speed);
		if (ret < 0)
			return ret;

		ldev->speed = speed;
	}

	led_trigger_remove(cdev);
	return count;
}

static const DEVICE_ATTR_RW(speed);

static ssize_t direction_show(struct device *dev,
			      const struct device_attribute *attr, char *buf)
{
	struct led_classdev *cdev = dev_get_drvdata(dev);
	struct led_classdev_dynamic *ldev = lcdev_to_dldev(cdev);

	guard(mutex)(&ldev->lock);

	if (ldev->direction >= ARRAY_SIZE(dl_direction_names) ||
	    !dl_direction_names[ldev->direction])
		return sysfs_emit(buf, "unknown\n");

	return sysfs_emit(buf, "%s\n", dl_direction_names[ldev->direction]);
}

static ssize_t direction_index_show(struct device *dev,
				    const struct device_attribute *attr,
				    char *buf)
{
	struct led_classdev *cdev = dev_get_drvdata(dev);
	struct led_classdev_dynamic *ldev = lcdev_to_dldev(cdev);

	guard(mutex)(&ldev->lock);

	return dl_emit_indexed_names(buf, dl_direction_names,
				     ARRAY_SIZE(dl_direction_names),
				     ldev->supported_directions, true);
}

static const DEVICE_ATTR_RO(direction_index);

static ssize_t direction_store(struct device *dev,
			       const struct device_attribute *attr,
			       const char *buf, size_t count)
{
	struct led_classdev *cdev = dev_get_drvdata(dev);
	struct led_classdev_dynamic *ldev = lcdev_to_dldev(cdev);
	int match, ret;

	if (!ldev->ops->set_direction || !ldev->supported_directions)
		return -EOPNOTSUPP;

	match = sysfs_match_string(dl_direction_names, buf);
	if (match < 0 || !(ldev->supported_directions & BIT(match)))
		return -EINVAL;

	guard(mutex)(&cdev->led_access);
	if (led_sysfs_is_disabled(cdev))
		return -EBUSY;

	scoped_guard(mutex, &ldev->lock) {
		ret = ldev->ops->set_direction(ldev, match);
		if (ret < 0)
			return ret;

		ldev->direction = match;
	}

	led_trigger_remove(cdev);
	return count;
}

static const DEVICE_ATTR_RW(direction);

static ssize_t effects_palette_show(struct device *dev,
				    const struct device_attribute *attr,
				    char *buf)
{
	struct led_classdev *cdev = dev_get_drvdata(dev);
	struct led_classdev_dynamic *ldev = lcdev_to_dldev(cdev);
	int len = 0;
	unsigned int i;

	guard(mutex)(&ldev->lock);

	for (i = 0; i < ldev->num_palette_entries; i++) {
		len += sysfs_emit_at(buf, len, "#%*phN%c",
				     (int)sizeof(ldev->palette[i]),
				     &ldev->palette[i],
				     (i == ldev->num_palette_entries - 1) ? '\n' : ' ');
	}

	if (!len)
		len = sysfs_emit(buf, "\n");

	return len;
}

static ssize_t max_palette_entries_show(struct device *dev,
					const struct device_attribute *attr,
					char *buf)
{
	struct led_classdev *cdev = dev_get_drvdata(dev);
	struct led_classdev_dynamic *ldev = lcdev_to_dldev(cdev);

	guard(mutex)(&ldev->lock);

	return sysfs_emit(buf, "%u\n", ldev->max_palette_entries);
}

static const DEVICE_ATTR_RO(max_palette_entries);

static ssize_t effects_palette_store(struct device *dev,
				     const struct device_attribute *attr,
				     const char *buf, size_t count)
{
	struct led_classdev *cdev = dev_get_drvdata(dev);
	struct led_classdev_dynamic *ldev = lcdev_to_dldev(cdev);
	int argc, i, ret;

	if (!ldev->ops->set_palette || !ldev->max_palette_entries)
		return -EOPNOTSUPP;

	char **argv __free(argv_free) = argv_split(GFP_KERNEL, buf, &argc);
	if (!argv)
		return -ENOMEM;

	if (!argc || (unsigned int)argc > ldev->max_palette_entries)
		return -EINVAL;

	struct dl_rgb *temp_palette __free(kfree) =
		kmalloc_objs(*temp_palette, argc);
	if (!temp_palette)
		return -ENOMEM;

	for (i = 0; i < argc; i++) {
		if (argv[i][0] != '#' || strlen(argv[i]) != 7)
			return -EINVAL;
		if (hex2bin((u8 *)&temp_palette[i], argv[i] + 1, 3) < 0)
			return -EINVAL;
	}

	guard(mutex)(&cdev->led_access);
	if (led_sysfs_is_disabled(cdev))
		return -EBUSY;

	scoped_guard(mutex, &ldev->lock) {
		ret = ldev->ops->set_palette(ldev, temp_palette, argc);
		if (ret < 0)
			return ret;

		memcpy(ldev->palette, temp_palette, argc * sizeof(*temp_palette));
		ldev->num_palette_entries = argc;
	}

	led_trigger_remove(cdev);
	return count;
}

static const DEVICE_ATTR_RW(effects_palette);

static ssize_t power_states_index_show(struct device *dev,
				       const struct device_attribute *attr,
				       char *buf)
{
	struct led_classdev *cdev = dev_get_drvdata(dev);
	struct led_classdev_dynamic *ldev = lcdev_to_dldev(cdev);

	guard(mutex)(&ldev->lock);

	return dl_emit_indexed_names(buf, dl_power_state_names,
				     ARRAY_SIZE(dl_power_state_names),
				     ldev->supported_power_states, true);
}

static const DEVICE_ATTR_RO(power_states_index);

static ssize_t power_states_show(struct device *dev,
				 const struct device_attribute *attr, char *buf)
{
	struct led_classdev *cdev = dev_get_drvdata(dev);
	struct led_classdev_dynamic *ldev = lcdev_to_dldev(cdev);

	guard(mutex)(&ldev->lock);

	return dl_emit_indexed_names(buf, dl_power_state_names,
				     ARRAY_SIZE(dl_power_state_names),
				     ldev->active_power_states, true);
}

static ssize_t power_states_store(struct device *dev,
				  const struct device_attribute *attr,
				  const char *buf, size_t count)
{
	struct led_classdev *cdev = dev_get_drvdata(dev);
	struct led_classdev_dynamic *ldev = lcdev_to_dldev(cdev);
	u32 target_states = 0;
	int argc, i, match, ret;

	if (!ldev->ops->set_power_states || !ldev->supported_power_states)
		return -EOPNOTSUPP;

	char **argv __free(argv_free) = argv_split(GFP_KERNEL, buf, &argc);
	if (!argv)
		return -ENOMEM;

	for (i = 0; i < argc; i++) {
		match = sysfs_match_string(dl_power_state_names, argv[i]);
		if (match < 0 || !(ldev->supported_power_states & BIT(match)))
			return -EINVAL;

		target_states |= BIT(match);
	}

	guard(mutex)(&cdev->led_access);
	if (led_sysfs_is_disabled(cdev))
		return -EBUSY;

	scoped_guard(mutex, &ldev->lock) {
		ret = ldev->ops->set_power_states(ldev, target_states);
		if (ret < 0)
			return ret;

		ldev->active_power_states = target_states;
	}

	led_trigger_remove(cdev);
	return count;
}

static const DEVICE_ATTR_RW(power_states);

/*
 * kernfs delivers bin-attribute writes in at most PAGE_SIZE chunks (and does
 * not expose atomic_write_len through sysfs). Stage partial writes and invoke
 * the driver only when the full direct_buffer payload (led_count *
 * direct_sample_size, default 3) has arrived. A short write that cannot grow
 * into that size is rejected. Any other non-zero offset is accepted only as
 * the next contiguous chunk.
 */
static ssize_t led_dynamic_stage_bin_write(struct led_classdev *cdev,
					   struct led_classdev_dynamic *ldev,
					   struct file *filp,
					   char *buf, loff_t off, size_t count,
					   size_t size,
					   int (*commit)(struct led_classdev_dynamic *ldev,
							 const u8 *data, size_t len))
{
	size_t end;
	int ret;

	if (!size || !count || off < 0)
		return -EINVAL;

	if (check_add_overflow((size_t)off, count, &end) || end > size)
		return -EINVAL;

	if (off == 0 && count < PAGE_SIZE && count != size)
		return -EINVAL;

	/*
	 * Match the documented lock order: led_access, validate and commit
	 * under ldev->lock, release ldev->lock, then call led_trigger_remove()
	 * only on success (cancel_work_sync() can wait for brightness workers
	 * that take ldev->lock). Rejected chunks and failed commits preserve
	 * any active trigger and brightness.
	 */
	guard(mutex)(&cdev->led_access);
	if (led_sysfs_is_disabled(cdev))
		return -EBUSY;

	scoped_guard(mutex, &ldev->lock) {
		if (off == 0) {
			if (!ldev->write_staging ||
			    ldev->write_staging_size != size) {
				u8 *staging = kmalloc(size, GFP_KERNEL);

				if (!staging)
					return -ENOMEM;
				kfree(ldev->write_staging);
				ldev->write_staging = staging;
				ldev->write_staging_size = size;
			}
			ldev->write_filled = 0;
			ldev->write_owner = filp;
		} else if (!ldev->write_staging ||
			   ldev->write_staging_size != size ||
			   (size_t)off != ldev->write_filled ||
			   ldev->write_owner != filp) {
			return -EINVAL;
		}

		memcpy(ldev->write_staging + off, buf, count);
		ldev->write_filled = end;

		if (end != size)
			return count;

		ret = commit(ldev, ldev->write_staging, size);
		ldev->write_filled = 0;
		ldev->write_owner = NULL;
		if (ret < 0)
			return ret;
	}

	led_trigger_remove(cdev);
	return count;
}

static int led_dynamic_commit_direct(struct led_classdev_dynamic *ldev,
				     const u8 *data, size_t len)
{
	int ret, direct_idx;

	ret = ldev->ops->direct_write(ldev, data, len);
	if (ret < 0)
		return ret;

	direct_idx = led_dynamic_effect_index(ldev, "direct");
	if (direct_idx >= 0)
		ldev->current_effect = direct_idx;

	return 0;
}

static ssize_t direct_buffer_write(struct file *filp, struct kobject *kobj,
				   const struct bin_attribute *bin_attr,
				   char *buf, loff_t off, size_t count)
{
	struct device *dev = kobj_to_dev(kobj);
	struct led_classdev *cdev = dev_get_drvdata(dev);
	struct led_classdev_dynamic *ldev = lcdev_to_dldev(cdev);
	size_t expected_size;

	if (!ldev->ops->direct_write)
		return -EOPNOTSUPP;

	if (check_mul_overflow((size_t)ldev->led_count,
			       (size_t)(ldev->direct_sample_size ?: 3),
			       &expected_size))
		return -EOVERFLOW;

	return led_dynamic_stage_bin_write(cdev, ldev, filp, buf, off, count,
					   expected_size,
					   led_dynamic_commit_direct);
}

static const struct bin_attribute bin_attr_direct_buffer =
	__BIN_ATTR_WO(direct_buffer, 0);

static const struct bin_attribute *const led_dynamic_bin_attrs[] = {
	&bin_attr_direct_buffer,
	NULL,
};

static int led_dynamic_validate(struct led_classdev_dynamic *ldev)
{
	size_t direct_size;
	unsigned int i;
	unsigned int stride = ldev->direct_sample_size ?: 3;

	if (check_mul_overflow((size_t)ldev->led_count, (size_t)stride,
			       &direct_size))
		return -EOVERFLOW;

	if (ldev->ops->set_effect) {
		if (!ldev->effects || !ldev->num_effects)
			return -EINVAL;

		for (i = 0; i < ldev->num_effects; i++) {
			if (!ldev->effects[i] || !*ldev->effects[i])
				return -EINVAL;
		}

		if (ldev->current_effect >= ldev->num_effects)
			return -EINVAL;
	}

	if (ldev->speed_min > ldev->speed_max)
		return -EINVAL;

	if (ldev->ops->set_speed &&
	    (ldev->speed < ldev->speed_min || ldev->speed > ldev->speed_max))
		return -EINVAL;

	if (ldev->direction >= DL_DIRECTION_MAX)
		return -EINVAL;

	if (ldev->supported_directions &&
	    !(ldev->supported_directions & BIT(ldev->direction)))
		return -EINVAL;

	if (ldev->num_palette_entries > ldev->max_palette_entries)
		return -EINVAL;

	if (ldev->num_palette_entries && !ldev->palette)
		return -EINVAL;

	if (ldev->active_power_states & ~ldev->supported_power_states)
		return -EINVAL;

	if (ldev->host) {
		if (!ldev->host->dev)
			return -EINVAL;
		if (ldev->host->led_dynamic ||
		    (ldev->host->flags & LED_DYNAMIC_LIGHTING))
			return -EBUSY;
	}

	return 0;
}

static umode_t dl_attr_is_visible(struct kobject *kobj,
				  const struct attribute *attr, int n)
{
	struct device *dev = kobj_to_dev(kobj);
	struct led_classdev *cdev = dev_get_drvdata(dev);
	struct led_classdev_dynamic *ldev = lcdev_to_dldev(cdev);

	if (attr == &dev_attr_power_states_index.attr ||
	    attr == &dev_attr_power_states.attr) {
		if (!ldev->supported_power_states || !ldev->ops->set_power_states)
			return 0;
	}

	if (attr == &dev_attr_speed_range.attr ||
	    attr == &dev_attr_speed.attr) {
		if (!ldev->ops->set_speed)
			return 0;
	}

	if (attr == &dev_attr_direction_index.attr ||
	    attr == &dev_attr_direction.attr) {
		if (!ldev->supported_directions || !ldev->ops->set_direction)
			return 0;
	}

	if (attr == &dev_attr_max_palette_entries.attr ||
	    attr == &dev_attr_effects_palette.attr) {
		if (!ldev->max_palette_entries || !ldev->ops->set_palette)
			return 0;
	}

	if (attr == &dev_attr_effect.attr ||
	    attr == &dev_attr_effect_index.attr) {
		if (!ldev->num_effects || !ldev->ops->set_effect)
			return 0;
	}

	if (attr == &dev_attr_enabled.attr ||
	    attr == &dev_attr_enabled_index.attr) {
		if (!ldev->ops->set_enabled)
			return 0;
	}

	return attr->mode;
}

static umode_t dl_bin_attr_is_visible(struct kobject *kobj,
				      const struct bin_attribute *attr, int n)
{
	struct device *dev = kobj_to_dev(kobj);
	struct led_classdev *cdev = dev_get_drvdata(dev);
	struct led_classdev_dynamic *ldev = lcdev_to_dldev(cdev);

	if (attr == &bin_attr_direct_buffer) {
		if (!ldev->ops->direct_write || !ldev->led_count)
			return 0;
	}

	return attr->attr.mode;
}

static size_t dl_bin_attr_size(struct kobject *kobj,
			       const struct bin_attribute *attr, int n)
{
	struct device *dev = kobj_to_dev(kobj);
	struct led_classdev *cdev = dev_get_drvdata(dev);
	struct led_classdev_dynamic *ldev = lcdev_to_dldev(cdev);

	if (attr == &bin_attr_direct_buffer)
		return (size_t)ldev->led_count * (ldev->direct_sample_size ?: 3);

	return attr->size;
}

static const struct attribute *const led_dynamic_attrs[] = {
	&dev_attr_zone_type.attr,
	&dev_attr_led_count.attr,
	&dev_attr_direct_sample_size.attr,
	&dev_attr_effect_index.attr,
	&dev_attr_effect.attr,
	&dev_attr_enabled.attr,
	&dev_attr_enabled_index.attr,
	&dev_attr_speed_range.attr,
	&dev_attr_speed.attr,
	&dev_attr_direction_index.attr,
	&dev_attr_direction.attr,
	&dev_attr_max_palette_entries.attr,
	&dev_attr_effects_palette.attr,
	&dev_attr_power_states_index.attr,
	&dev_attr_power_states.attr,
	NULL,
};

static const struct attribute_group led_dynamic_group = {
	.is_visible_const = dl_attr_is_visible,
	.is_bin_visible = dl_bin_attr_is_visible,
	.bin_size = dl_bin_attr_size,
	.attrs_const = led_dynamic_attrs,
	.bin_attrs = led_dynamic_bin_attrs,
};

static const struct attribute_group *led_dynamic_groups[] = {
	&led_dynamic_group,
	NULL,
};

static const struct device_type led_dynamic_device_type = {
	.name = "dynamic",
	.groups = led_dynamic_groups,
};

static void led_dynamic_release_resources(struct led_classdev_dynamic *ldev)
{
	if (ldev->palette_allocated) {
		kfree(ldev->palette);
		ldev->palette = NULL;
		ldev->num_palette_entries = 0;
		ldev->palette_allocated = false;
	}
	kfree(ldev->write_staging);
	ldev->write_staging = NULL;
	ldev->write_staging_size = 0;
	ldev->write_filled = 0;
	ldev->write_owner = NULL;
	mutex_destroy(&ldev->lock);
}

int led_classdev_dynamic_register_ext(struct device *parent,
				      struct led_classdev_dynamic *ldev,
				      struct led_init_data *init_data)
{
	struct led_classdev *cdev;
	int ret;

	if (!ldev || !ldev->ops)
		return -EINVAL;

	/*
	 * Host attach adds attributes to an already-registered LED. parent and
	 * init_data apply only to standalone registration of ldev->cdev.
	 */
	if (ldev->host && (parent || init_data))
		return -EINVAL;

	/*
	 * One-shot registration: refuse a second register without unregister.
	 * mutex_init() must not run on a live lock.
	 */
	if (ldev->attached ||
	    ldev->cdev.led_dynamic ||
	    (ldev->cdev.flags & LED_DYNAMIC_LIGHTING) ||
	    (ldev->host && ldev->host->led_dynamic))
		return -EBUSY;

	ret = led_dynamic_validate(ldev);
	if (ret)
		return ret;

	mutex_init(&ldev->lock);
	ldev->attached = false;
	ldev->palette_allocated = false;
	ldev->write_staging = NULL;
	ldev->write_staging_size = 0;
	ldev->write_filled = 0;

	if (ldev->max_palette_entries > 0 && !ldev->palette) {
		ldev->palette = kzalloc_objs(*ldev->palette,
					     ldev->max_palette_entries);
		if (!ldev->palette) {
			mutex_destroy(&ldev->lock);
			return -ENOMEM;
		}
		ldev->palette_allocated = true;
	}

	/*
	 * Host-attach cannot use dev->type because the host device is already
	 * registered and its dev->type may belong to another LED class (such
	 * as multicolor). Adding a single group keeps the post-registration
	 * visibility window as small as possible.
	 */
	if (ldev->host) {
		cdev = ldev->host;
		cdev->led_dynamic = ldev;
		cdev->flags |= LED_DYNAMIC_LIGHTING;
		ldev->attached = true;

		ret = device_add_group(cdev->dev, &led_dynamic_group);
		if (ret) {
			cdev->led_dynamic = NULL;
			cdev->flags &= ~LED_DYNAMIC_LIGHTING;
			ldev->attached = false;
			led_dynamic_release_resources(ldev);
			return ret;
		}

		return 0;
	}

	/*
	 * Standalone registration mirrors multicolor/flash: assign a
	 * dedicated device_type between led_classdev_init() and
	 * led_classdev_add() so Dynamic Lighting attributes are created
	 * atomically without overwriting driver-provided cdev->groups.
	 *
	 * The hw-controlled trigger interface is intentionally not reused
	 * here: hw-controlled triggers hide brightness while active, whereas
	 * a Dynamic Lighting effect is a persistent state with brightness
	 * acting as a dimmer and zone power gated separately by enabled.
	 */
	cdev = &ldev->cdev;
	cdev->flags |= LED_DYNAMIC_LIGHTING;
	cdev->led_dynamic = ldev;

	ret = led_classdev_init(parent, cdev, init_data);
	if (!ret) {
		cdev->dev->type = &led_dynamic_device_type;
		ret = led_classdev_add(cdev, init_data);
	}
	if (ret) {
		led_dynamic_release_resources(ldev);
		cdev->led_dynamic = NULL;
		cdev->flags &= ~LED_DYNAMIC_LIGHTING;
	}

	return ret;
}
EXPORT_SYMBOL_GPL(led_classdev_dynamic_register_ext);

void led_classdev_dynamic_unregister(struct led_classdev_dynamic *ldev)
{
	struct led_classdev *cdev;

	if (!ldev)
		return;

	if (ldev->attached) {
		cdev = ldev->host;
		if (cdev && cdev->dev)
			device_remove_group(cdev->dev, &led_dynamic_group);
		if (cdev) {
			cdev->led_dynamic = NULL;
			cdev->flags &= ~LED_DYNAMIC_LIGHTING;
		}
		led_dynamic_release_resources(ldev);
		ldev->attached = false;
		return;
	}

	cdev = &ldev->cdev;
	led_classdev_unregister(cdev);
	cdev->led_dynamic = NULL;
	cdev->flags &= ~LED_DYNAMIC_LIGHTING;
	led_dynamic_release_resources(ldev);
}
EXPORT_SYMBOL_GPL(led_classdev_dynamic_unregister);

static void devm_led_classdev_dynamic_release(struct device *dev, void *res)
{
	led_classdev_dynamic_unregister(*(struct led_classdev_dynamic **)res);
}

int devm_led_classdev_dynamic_register_ext(struct device *parent,
					   struct led_classdev_dynamic *ldev,
					   struct led_init_data *init_data)
{
	struct led_classdev_dynamic **dr;
	struct device *owner = parent;
	int ret;

	/*
	 * Host attachment registers with parent=NULL, but devres still needs a
	 * real device. Use the host LED's device as the managed-owner.
	 */
	if (ldev && ldev->host) {
		if (!ldev->host->dev)
			return -EINVAL;
		owner = ldev->host->dev;
	} else if (!parent) {
		return -EINVAL;
	}

	dr = devres_alloc(devm_led_classdev_dynamic_release,
			  sizeof(*dr), GFP_KERNEL);
	if (!dr)
		return -ENOMEM;

	ret = led_classdev_dynamic_register_ext(ldev && ldev->host ? NULL : parent,
						ldev, init_data);
	if (ret) {
		devres_free(dr);
		return ret;
	}

	*dr = ldev;
	devres_add(owner, dr);

	return 0;
}
EXPORT_SYMBOL_GPL(devm_led_classdev_dynamic_register_ext);

static int devm_led_classdev_dynamic_match(struct device *dev,
					   void *res, void *data)
{
	struct led_classdev_dynamic **p = res;

	if (WARN_ON(!p || !*p))
		return 0;

	return *p == data;
}

void devm_led_classdev_dynamic_unregister(struct device *dev,
					  struct led_classdev_dynamic *ldev)
{
	struct device *owner = dev;

	/*
	 * Host attachment stores the managed resource on host->dev (see
	 * register_ext). Search the same owner on explicit unregister.
	 */
	if (ldev && ldev->host && ldev->host->dev)
		owner = ldev->host->dev;

	WARN_ON(devres_release(owner,
			       devm_led_classdev_dynamic_release,
			       devm_led_classdev_dynamic_match, ldev));
}
EXPORT_SYMBOL_GPL(devm_led_classdev_dynamic_unregister);

MODULE_AUTHOR("Marco Scardovi <scardracs@disroot.org>");
MODULE_AUTHOR("Denis Benato <denis.benato@linux.dev>");
MODULE_DESCRIPTION("LED Dynamic Lighting Class Interface");
MODULE_LICENSE("GPL");
