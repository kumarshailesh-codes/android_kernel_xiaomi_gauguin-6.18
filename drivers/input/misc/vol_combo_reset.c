// SPDX-License-Identifier: GPL-2.0-only
#include <linux/init.h>
#include <linux/input.h>
#include <linux/jiffies.h>
#include <linux/module.h>
#include <linux/reboot.h>
#include <linux/slab.h>
#include <linux/spinlock.h>
#include <linux/string.h>
#include <linux/timer.h>

#define COMBO_HOLD_MS 7000

static DEFINE_SPINLOCK(combo_lock);
static bool volup_down;
static bool voldown_down;
static bool combo_fired;
static struct input_dev *volup_dev;
static struct input_dev *voldown_dev;
static struct timer_list combo_timer;

static void vol_combo_timeout(struct timer_list *t)
{
	unsigned long flags;
	bool trigger = false;

	spin_lock_irqsave(&combo_lock, flags);
	if (volup_down && voldown_down && !combo_fired) {
		combo_fired = true;
		trigger = true;
	}
	spin_unlock_irqrestore(&combo_lock, flags);

	if (trigger) {
		pr_emerg("vol-combo: 7s hold reached, restarting\n");
		emergency_restart();
	}
}

static void vol_combo_event(struct input_handle *handle, unsigned int type,
			    unsigned int code, int value)
{
	unsigned long flags;

	if (type != EV_KEY || value == 2)
		return;
	if (code != KEY_VOLUMEUP && code != KEY_VOLUMEDOWN)
		return;

	spin_lock_irqsave(&combo_lock, flags);
	if (code == KEY_VOLUMEUP) {
		volup_down = !!value;
		volup_dev = value ? handle->dev : NULL;
	} else {
		voldown_down = !!value;
		voldown_dev = value ? handle->dev : NULL;
	}

	if (volup_down && voldown_down && !combo_fired) {
		if (!timer_pending(&combo_timer))
			mod_timer(&combo_timer,
				  jiffies + msecs_to_jiffies(COMBO_HOLD_MS));
	} else {
		timer_delete(&combo_timer);
	}
	spin_unlock_irqrestore(&combo_lock, flags);
}

static bool vol_combo_match(struct input_handler *handler, struct input_dev *dev)
{
	if (!dev->name)
		return false;
	return !strcmp(dev->name, "qpnp_pon") || !strcmp(dev->name, "gpio-keys");
}

static int vol_combo_connect(struct input_handler *handler,
			     struct input_dev *dev,
			     const struct input_device_id *id)
{
	struct input_handle *handle;
	int err;

	handle = kzalloc(sizeof(*handle), GFP_KERNEL);
	if (!handle)
		return -ENOMEM;

	handle->dev = dev;
	handle->handler = handler;
	handle->name = "vol_combo_reset";

	err = input_register_handle(handle);
	if (err)
		goto err_free;

	err = input_open_device(handle);
	if (err)
		goto err_unreg;

	return 0;

err_unreg:
	input_unregister_handle(handle);
err_free:
	kfree(handle);
	return err;
}

static void vol_combo_disconnect(struct input_handle *handle)
{
	unsigned long flags;
	bool cancel = false;

	spin_lock_irqsave(&combo_lock, flags);
	if (volup_dev == handle->dev) {
		volup_down = false;
		volup_dev = NULL;
		cancel = true;
	}
	if (voldown_dev == handle->dev) {
		voldown_down = false;
		voldown_dev = NULL;
		cancel = true;
	}
	spin_unlock_irqrestore(&combo_lock, flags);

	if (cancel)
		timer_delete_sync(&combo_timer);

	input_close_device(handle);
	input_unregister_handle(handle);
	kfree(handle);
}

static const struct input_device_id vol_combo_ids[] = {
	{
		.flags = INPUT_DEVICE_ID_MATCH_EVBIT | INPUT_DEVICE_ID_MATCH_KEYBIT,
		.evbit = { BIT_MASK(EV_KEY) },
		.keybit = { [BIT_WORD(KEY_VOLUMEUP)] = BIT_MASK(KEY_VOLUMEUP) },
	},
	{
		.flags = INPUT_DEVICE_ID_MATCH_EVBIT | INPUT_DEVICE_ID_MATCH_KEYBIT,
		.evbit = { BIT_MASK(EV_KEY) },
		.keybit = { [BIT_WORD(KEY_VOLUMEDOWN)] = BIT_MASK(KEY_VOLUMEDOWN) },
	},
	{ },
};

static struct input_handler vol_combo_handler = {
	.event = vol_combo_event,
	.match = vol_combo_match,
	.connect = vol_combo_connect,
	.disconnect = vol_combo_disconnect,
	.name = "vol_combo_reset",
	.id_table = vol_combo_ids,
};

static int __init vol_combo_init(void)
{
	timer_setup(&combo_timer, vol_combo_timeout, 0);
	return input_register_handler(&vol_combo_handler);
}

static void __exit vol_combo_exit(void)
{
	input_unregister_handler(&vol_combo_handler);
	timer_delete_sync(&combo_timer);
}

module_init(vol_combo_init);
module_exit(vol_combo_exit);
MODULE_LICENSE("GPL");
