/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 * SPDX-License-Identifier: GPL-2.0-only
 */

#include <linux/kernel.h>
#include <linux/version.h>
#include <linux/module.h>
#include <linux/platform_device.h>
#include <linux/reset.h>
#include <linux/fs.h>
#include <linux/of.h>
#include <linux/miscdevice.h>
#include <linux/uaccess.h>
#include <linux/string.h>

#include <uapi/linux/urst_ioctl.h>

#define URST_MAX_CTRLS 64

struct urst_ctrl_entry {
	const char *rctrl_name;
	struct reset_control *rctrl;
};

struct urst_device {
	__u32 resets_count;
	struct urst_ctrl_entry reset_ctrls[URST_MAX_CTRLS];
	struct miscdevice miscdev;
};

static long urst_ioctl_get_domains_count(struct urst_device *urst_dev,
					 __u32 __user *arg)
{
	if (copy_to_user(arg, &urst_dev->resets_count, sizeof(*arg)))
		return -EFAULT;

	return 0;
}

static long urst_ioctl_get_domain_info(struct urst_device *urst_dev,
				       struct urst_info *arg)
{
	struct urst_info info;

	if (copy_from_user(&info, arg, sizeof(info)))
		return -EFAULT;

	if (info.id >= urst_dev->resets_count)
		return -EINVAL;

	if (strscpy(info.name, urst_dev->reset_ctrls[info.id].rctrl_name,
		    sizeof(info.name)) < 0) {
		/* String truncated */
	}

	if (copy_to_user(arg, &info, sizeof(info)))
		return -EFAULT;

	return 0;
}

static long urst_ioctl_reset(struct urst_device *urst_dev,
			     struct urst_reset *arg)
{
	int ret = 0;
	struct urst_reset reset;
	struct reset_control *rctrl;

	if (copy_from_user(&reset, arg, sizeof(reset)))
		return -EFAULT;

	if (reset.id >= urst_dev->resets_count)
		return -EINVAL;

	rctrl = urst_dev->reset_ctrls[reset.id].rctrl;

	switch (reset.action) {
	case URST_ACTION_RESET:
		ret = reset_control_reset(rctrl);
		break;
	case URST_ACTION_ASSERT:
		ret = reset_control_assert(rctrl);
		break;
	case URST_ACTION_DEASSERT:
		ret = reset_control_deassert(rctrl);
		break;
	default:
		return -EINVAL;
	}

	return ret;
}

static long urst_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	struct miscdevice *urst_miscdev = file->private_data;
	struct platform_device *pdev =
		container_of(urst_miscdev->parent, struct platform_device, dev);
	struct urst_device *urst_dev = platform_get_drvdata(pdev);

	switch (cmd) {
	case URST_IOCTL_GET_CONTROLLERS_COUNT:
		return urst_ioctl_get_domains_count(urst_dev, (__u32 *)arg);
	case URST_IOCTL_GET_CONTROLLER_INFO:
		return urst_ioctl_get_domain_info(urst_dev,
						  (struct urst_info *)arg);
	case URST_IOCTL_RESET:
		return urst_ioctl_reset(urst_dev, (struct urst_reset *)arg);
	default:
		break;
	}

	return -EINVAL;
}

static const struct file_operations urst_fops = { .owner = THIS_MODULE,
						  .unlocked_ioctl =
							  urst_ioctl };

static int __init urst_probe(struct platform_device *pdev)
{
	int ret = 0;
	struct urst_device *urst_dev;
	struct device_node *of_node = pdev->dev.of_node;
	struct property *property;
	int num_resets, num_reset_names, i;

	/* parse device tree for resets and reset-names */
	property = of_find_property(of_node, "resets", NULL);
	if (!property) {
		dev_err(&pdev->dev, "%s has no 'resets' property.\n",
			of_node->name);
		return -EINVAL;
	}

	num_resets =
		of_count_phandle_with_args(of_node, "resets", "#reset-cells");

	property = of_find_property(of_node, "reset-names", NULL);
	if (!property) {
		dev_err(&pdev->dev, "%s has no 'resets' property.\n",
			of_node->name);
		return -EINVAL;
	}

	num_reset_names = of_property_count_strings(of_node, "reset-names");

	if (num_resets != num_reset_names) {
		dev_err(&pdev->dev,
			"%s inconsistent number of entries in reset properties (%d vs %d).\n",
			of_node->name, num_resets, num_reset_names);
		return -EINVAL;
	}

	urst_dev = devm_kzalloc(&pdev->dev, sizeof(*urst_dev), GFP_KERNEL);
	if (!urst_dev) {
		dev_err(&pdev->dev, "Memory allocation error.\n");
		return -ENOMEM;
	}

	platform_set_drvdata(pdev, urst_dev);

	if (num_resets == 0) {
		dev_info(&pdev->dev, "No reset controllers configured.\n");
	} else {
		bool exclusive;

		dev_info(&pdev->dev, "Registering reset domains :\n");

		for (i = 0; i < num_resets && i < URST_MAX_CTRLS; i++) {
			struct urst_ctrl_entry *rce = &urst_dev->reset_ctrls[i];

			exclusive = true;

			/* get reset name from device tree */
			of_property_read_string_index(of_node, "reset-names", i,
						      &rce->rctrl_name);

			if (IS_ERR(rce->rctrl_name)) {
				dev_err(&pdev->dev,
					"Could not obtain name of reset controller at index %d.\n",
					i);
				return PTR_ERR(rce->rctrl_name);
			}

			/* try to get exclusive access */
			rce->rctrl = devm_reset_control_get_exclusive_by_index(
				&pdev->dev, i);

			if (IS_ERR(rce->rctrl)) {
				/* try to get shared access */
				rce->rctrl =
					devm_reset_control_get_shared_by_index(
						&pdev->dev, i);

				if (IS_ERR(rce->rctrl)) {
					dev_err(&pdev->dev,
						"Could not get reset controller [%s] with index %d.\n",
						rce->rctrl_name, i);
					return PTR_ERR(rce->rctrl);
				}

				exclusive = false;
			}

			dev_info(&pdev->dev, "reset[%d] = %s (%s)\n", i,
				 rce->rctrl_name,
				 exclusive ? "exclusive" : "shared");
		}
	}

	urst_dev->resets_count = num_resets;

	urst_dev->miscdev.minor = MISC_DYNAMIC_MINOR;
	urst_dev->miscdev.name = "urst";
	urst_dev->miscdev.fops = &urst_fops;
	urst_dev->miscdev.parent = &pdev->dev;
	ret = misc_register(&urst_dev->miscdev);
	if (ret) {
		dev_err(urst_dev->miscdev.this_device,
			"failed to register misc device %d\n", ret);
		return ret;
	}

	dev_info(&pdev->dev, "registered '%s' %d:%d\n", urst_dev->miscdev.name,
		 MISC_MAJOR, urst_dev->miscdev.minor);

	return ret;
}

#if LINUX_VERSION_CODE < KERNEL_VERSION(6, 11, 0)
static int __exit urst_remove(struct platform_device *pdev)
#else
static void urst_remove(struct platform_device *pdev)
#endif
{
	struct urst_device *urst_dev = platform_get_drvdata(pdev);

	dev_info(&pdev->dev, "removing");
	misc_deregister(&urst_dev->miscdev);
#if LINUX_VERSION_CODE < KERNEL_VERSION(6, 11, 0)
	return 0;
#endif
}

static const struct of_device_id urst_dt_match[] = {
	{ .compatible = "coqos,urst" },
	{ .compatible = "opsy,urst" },
	{}
};

static struct platform_driver urst_driver = {
	.driver = {
		.name = "urst",
		.of_match_table = urst_dt_match,
	},
#if LINUX_VERSION_CODE < KERNEL_VERSION(6, 11, 0)
	.remove = __exit_p(urst_remove),
#else
	.remove = urst_remove,
#endif
};

module_platform_driver_probe(urst_driver, urst_probe);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("Qualcomm Innovation Center, Inc.");
MODULE_DESCRIPTION("Reset controller access driver");
