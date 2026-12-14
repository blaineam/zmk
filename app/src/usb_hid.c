/*
 * Copyright (c) 2020 The ZMK Contributors
 *
 * SPDX-License-Identifier: MIT
 */

/*
 * USB HID layout (KVM-compatible):
 *
 *   HID_0  plain boot keyboard. NO report IDs, 8-byte input report
 *          (modifiers, reserved, 6 keys) and a 1-byte LED output report.
 *          This is what a KVM's keyboard emulation / BIOS expects.
 *   HID_1  raw/VIA interface (launcher.c)
 *   HID_2  everything that needs report IDs: NKRO overflow, consumer, mouse.
 *
 * Previously everything shared HID_0 with report IDs while still claiming to
 * be a boot keyboard, so every keyboard report started with an extra 0x01.
 * BLE (HOG) keeps using zmk_hid_report_desc from hid.h unchanged.
 */

#include <zephyr/device.h>
#include <zephyr/init.h>

#include <zephyr/usb/usb_device.h>
#include <zephyr/usb/class/usb_hid.h>

#include <zmk/usb.h>
#include <zmk/hid.h>
#include <zmk/keymap.h>
#include <zmk/event_manager.h>
#include <zmk/endpoints.h>

LOG_MODULE_DECLARE(zmk, CONFIG_ZMK_LOG_LEVEL);

void keyboad_led_set_onoff(uint8_t led_state);
uint32_t get_usb_sof_count(void);

#if CONFIG_ZMK_HID_KEYBOARD_REPORT_SIZE != 6
#error "USB boot keyboard descriptor assumes a 6 key report"
#endif

#define USB_BOOT_KB_REPORT_LEN 8 /* modifiers, reserved, 6 keys */

/* HID_0: standard boot keyboard, no report ID. */
static const uint8_t zmk_usb_kbd_report_desc[] = {
    HID_USAGE_PAGE(HID_USAGE_GEN_DESKTOP),
    HID_USAGE(HID_USAGE_GD_KEYBOARD),
    HID_COLLECTION(HID_COLLECTION_APPLICATION),
    HID_USAGE_PAGE(HID_USAGE_KEY),
    HID_USAGE_MIN8(HID_USAGE_KEY_KEYBOARD_LEFTCONTROL),
    HID_USAGE_MAX8(HID_USAGE_KEY_KEYBOARD_RIGHT_GUI),
    HID_LOGICAL_MIN8(0x00),
    HID_LOGICAL_MAX8(0x01),
    HID_REPORT_SIZE(0x01),
    HID_REPORT_COUNT(0x08),
    HID_INPUT(ZMK_HID_MAIN_VAL_DATA | ZMK_HID_MAIN_VAL_VAR | ZMK_HID_MAIN_VAL_ABS),

    HID_REPORT_SIZE(0x08),
    HID_REPORT_COUNT(0x01),
    HID_INPUT(ZMK_HID_MAIN_VAL_CONST | ZMK_HID_MAIN_VAL_VAR | ZMK_HID_MAIN_VAL_ABS),

    HID_REPORT_SIZE(1),
    HID_REPORT_COUNT(5),
    HID_USAGE_PAGE(HID_USAGE_GEN_LEDS),
    HID_USAGE_MIN8(1),
    HID_USAGE_MAX8(5),
    HID_OUTPUT(0x02),
    HID_REPORT_SIZE(3),
    HID_REPORT_COUNT(1),
    HID_OUTPUT(0x03),

    HID_USAGE_PAGE(HID_USAGE_KEY),
    HID_LOGICAL_MIN8(0x00),
    HID_LOGICAL_MAX16(0xFF, 0x00),
    HID_USAGE_MIN8(0x00),
    HID_USAGE_MAX8(0xFF),
    HID_REPORT_SIZE(0x08),
    HID_REPORT_COUNT(CONFIG_ZMK_HID_KEYBOARD_REPORT_SIZE),
    HID_INPUT(ZMK_HID_MAIN_VAL_DATA | ZMK_HID_MAIN_VAL_ARRAY | ZMK_HID_MAIN_VAL_ABS),
    HID_END_COLLECTION,
};

/* HID_2: NKRO overflow, consumer and mouse, all with report IDs. */
static const uint8_t zmk_usb_ext_report_desc[] = {
#if CONFIG_ADAPATIVE_NKRO
    HID_USAGE_PAGE(HID_USAGE_GEN_DESKTOP),
    HID_USAGE(HID_USAGE_GD_KEYBOARD),
    HID_COLLECTION(HID_COLLECTION_APPLICATION),
    HID_REPORT_ID(ZMK_HID_REPORT_ID_KEYBOARD_NKRO),
    HID_USAGE_PAGE(HID_USAGE_KEY),
    HID_USAGE_MIN8(HID_USAGE_KEY_KEYBOARD_LEFTCONTROL),
    HID_USAGE_MAX8(HID_USAGE_KEY_KEYBOARD_RIGHT_GUI),
    HID_LOGICAL_MIN8(0x00),
    HID_LOGICAL_MAX8(0x01),
    HID_REPORT_SIZE(0x01),
    HID_REPORT_COUNT(0x08),
    HID_INPUT(ZMK_HID_MAIN_VAL_DATA | ZMK_HID_MAIN_VAL_VAR | ZMK_HID_MAIN_VAL_ABS),

    HID_LOGICAL_MIN8(0x00),
    HID_LOGICAL_MAX8(0x01),
    HID_USAGE_MIN8(0x00),
    HID_USAGE_MAX8(ZMK_HID_KEYBOARD_NKRO_MAX_USAGE),
    HID_REPORT_SIZE(0x01),
    HID_REPORT_COUNT(ZMK_HID_KEYBOARD_NKRO_MAX_USAGE + 1),
    HID_INPUT(ZMK_HID_MAIN_VAL_DATA | ZMK_HID_MAIN_VAL_VAR | ZMK_HID_MAIN_VAL_ABS),
    HID_END_COLLECTION,
#endif

    HID_USAGE_PAGE(HID_USAGE_CONSUMER),
    HID_USAGE(HID_USAGE_CONSUMER_CONSUMER_CONTROL),
    HID_COLLECTION(HID_COLLECTION_APPLICATION),
    HID_REPORT_ID(ZMK_HID_REPORT_ID_CONSUMER),
    HID_USAGE_PAGE(HID_USAGE_CONSUMER),
#if IS_ENABLED(CONFIG_ZMK_HID_CONSUMER_REPORT_USAGES_BASIC)
    HID_LOGICAL_MIN8(0x00),
    HID_LOGICAL_MAX16(0xFF, 0x00),
    HID_USAGE_MIN8(0x00),
    HID_USAGE_MAX8(0xFF),
    HID_REPORT_SIZE(0x08),
#elif IS_ENABLED(CONFIG_ZMK_HID_CONSUMER_REPORT_USAGES_FULL)
    HID_LOGICAL_MIN8(0x00),
    HID_LOGICAL_MAX16(0xFF, 0x0F),
    HID_USAGE_MIN8(0x00),
    HID_USAGE_MAX16(0xFF, 0x0F),
    HID_REPORT_SIZE(0x10),
#else
#error "A proper consumer HID report usage range must be selected"
#endif
    HID_REPORT_COUNT(CONFIG_ZMK_HID_CONSUMER_REPORT_SIZE),
    HID_INPUT(ZMK_HID_MAIN_VAL_DATA | ZMK_HID_MAIN_VAL_ARRAY | ZMK_HID_MAIN_VAL_ABS),
    HID_END_COLLECTION,

    HID_USAGE_PAGE(HID_USAGE_GEN_DESKTOP),
    HID_USAGE(HID_USAGE_GD_MOUSE),
    HID_COLLECTION(HID_COLLECTION_APPLICATION),
        HID_REPORT_ID(ZMK_HID_REPORT_ID_MOUSE),
        HID_USAGE(HID_USAGE_GEN_DESKTOP_POINTER),
        HID_COLLECTION(HID_COLLECTION_PHYSICAL),
            HID_USAGE_PAGE(HID_USAGE_GEN_BUTTON),
            HID_USAGE_MIN8(0x01),
            HID_USAGE_MAX8(0x08),
            HID_LOGICAL_MIN8(0x00),
            HID_LOGICAL_MAX8(0x01),
            HID_REPORT_SIZE(1),
            HID_REPORT_COUNT(8),
            HID_INPUT(ZMK_HID_MAIN_VAL_DATA | ZMK_HID_MAIN_VAL_VAR | ZMK_HID_MAIN_VAL_ABS),

            HID_USAGE_PAGE(HID_USAGE_GEN_DESKTOP),
            HID_USAGE(HID_USAGE_GEN_DESKTOP_X),
            HID_USAGE(HID_USAGE_GEN_DESKTOP_Y),
            HID_USAGE(HID_USAGE_GEN_DESKTOP_WHEEL),
            HID_LOGICAL_MIN8(-127),
            HID_LOGICAL_MAX8(127),
            HID_REPORT_SIZE(8),
            HID_REPORT_COUNT(3),
            HID_INPUT(ZMK_HID_MAIN_VAL_DATA | ZMK_HID_MAIN_VAL_VAR | ZMK_HID_MAIN_VAL_REL),

            HID_USAGE_PAGE(HID_USAGE_CONSUMER),
            HID_USAGE_2(0x38,0x02), //AC Pan
            HID_LOGICAL_MIN8(-127),
            HID_LOGICAL_MAX8(127),
            HID_REPORT_SIZE(8),
            HID_REPORT_COUNT(1),
            HID_INPUT(ZMK_HID_MAIN_VAL_DATA | ZMK_HID_MAIN_VAL_VAR | ZMK_HID_MAIN_VAL_REL),
        HID_END_COLLECTION,
    HID_END_COLLECTION,
};

static const struct device *hid_dev;     /* HID_0: boot keyboard */
static const struct device *hid_ext_dev; /* HID_2: IDs (NKRO/consumer/mouse) */

static K_SEM_DEFINE(hid_sem, 1, 1);
static K_SEM_DEFINE(hid_ext_sem, 1, 1);

/* Kept for usb.c. The boot keyboard report is identical in both protocols. */
void zmk_usb_set_protocol_report(void) {}

static void zmk_usb_protocol_change(const struct device *dev, uint8_t protocol)
{
    LOG_DBG("usb protocol:%d", protocol);
}

/* No report ID on HID_0: the first byte is the LED bitmap. */
static void out_ready_cb(const struct device *dev)
{
    uint8_t rev_buf[32]={0};
    uint32_t rev_bytes =0;
    hid_int_ep_read(dev,rev_buf,sizeof(rev_buf),&rev_bytes);
    LOG_HEXDUMP_DBG(rev_buf,rev_bytes,"rx");
    if (rev_bytes >= 1 && get_current_transport()==ZMK_TRANSPORT_USB)
        keyboad_led_set_onoff(rev_buf[0]);
}

static void in_ready_cb(const struct device *dev) { k_sem_give(&hid_sem); }
static void in_ext_ready_cb(const struct device *dev) { k_sem_give(&hid_ext_sem); }

static int zmk_usb_hid_set_report(const struct device *dev, struct usb_setup_packet *setup,
                                  int32_t *len, uint8_t **data) {
    LOG_HEXDUMP_DBG(*data, *len, "set report");
    if (*len >= 1) {
        keyboad_led_set_onoff((*data)[0]);
    }
    return 0;
}
static const struct hid_ops ops = {
    .int_in_ready = in_ready_cb,
    .int_out_ready = out_ready_cb,
    .set_report = zmk_usb_hid_set_report,
    .protocol_change = zmk_usb_protocol_change
};
static const struct hid_ops ext_ops = {
    .int_in_ready = in_ext_ready_cb,
};

static void wait_usb_awake(void)
{
    for(int i=0;i<50;i++)
    {
        k_msleep(100);
        if(!usb_get_remote_wakeup_status()|| get_usb_sof_count()>100)
        {
            LOG_ERR("i:%d,sof:%d",i,get_usb_sof_count());
            break;
        }
    }
}

int zmk_usb_hid_send_report(const uint8_t *report, size_t len) {
    switch (zmk_usb_get_status()) {

    case USB_DC_ERROR:
    case USB_DC_RESET:
    case USB_DC_DISCONNECTED:
    case USB_DC_UNKNOWN:
        return -ENODEV;
    case USB_DC_SUSPEND:
         usb_wakeup_request();
         wait_usb_awake();
    default: {
        int err;
        LOG_HEXDUMP_DBG(report,len,"usb");

        if (report[0] == ZMK_HID_REPORT_ID_KEYBOARD) {
            /* Boot keyboard: drop the report ID, send exactly 8 bytes. */
            int sem_err = k_sem_take(&hid_sem, K_MSEC(100));
            if (sem_err) {
                LOG_ERR("sem err:%d",sem_err);
            }
            err = hid_int_ep_write(hid_dev, &report[1], USB_BOOT_KB_REPORT_LEN, NULL);
            if (err) {
                LOG_ERR("err:%d",err);
                k_sem_give(&hid_sem);
            }
            return err;
        }

        int sem_err = k_sem_take(&hid_ext_sem, K_MSEC(100));
        if (sem_err) {
            LOG_ERR("sem err:%d",sem_err);
        }
#if CONFIG_ADAPATIVE_NKRO
        if (report[0] == ZMK_HID_REPORT_ID_KEYBOARD_NKRO) {
            /* id, modifiers, bitmap (skip the reserved byte) */
            uint8_t buffer[(ZMK_HID_KEYBOARD_NKRO_MAX_USAGE + 1) / 8 + 2];
            buffer[0] = report[0];
            buffer[1] = report[1];
            memcpy(buffer + 2, report + 3, (ZMK_HID_KEYBOARD_NKRO_MAX_USAGE + 1) / 8);
            err = hid_int_ep_write(hid_ext_dev, buffer, len - 1, NULL);
        } else
#endif
        {
            err = hid_int_ep_write(hid_ext_dev, report, len, NULL);
        }
        if (err) {
            LOG_ERR("err:%d",err);
            k_sem_give(&hid_ext_sem);
        }
        return err;
    }
    }
}

static void clear_boot_subclass(const struct device *dev)
{
    const struct usb_cfg_data *cfg = dev->config;
    struct usb_if_descriptor *if_desc = cfg->interface_descriptor;

    /* Zephyr marks every HID interface as a boot interface when
     * CONFIG_USB_HID_BOOT_PROTOCOL is on; only the keyboard is one. */
    if_desc->bInterfaceSubClass = 0;
    if_desc->bInterfaceProtocol = 0;
}

static int zmk_usb_hid_init(const struct device *_arg) {
    hid_dev = device_get_binding("HID_0");
    hid_ext_dev = device_get_binding("HID_2");
    if (hid_dev == NULL || hid_ext_dev == NULL) {
        LOG_ERR("Unable to locate HID device");
        return -EINVAL;
    }

    usb_hid_register_device(hid_dev, zmk_usb_kbd_report_desc, sizeof(zmk_usb_kbd_report_desc), &ops);
    usb_hid_init(hid_dev);
    usb_hid_set_proto_code(hid_dev,1);//set boot keyboard!

    usb_hid_register_device(hid_ext_dev, zmk_usb_ext_report_desc, sizeof(zmk_usb_ext_report_desc), &ext_ops);
    usb_hid_init(hid_ext_dev);
    clear_boot_subclass(hid_ext_dev);
    return 0;
}

SYS_INIT(zmk_usb_hid_init, APPLICATION, CONFIG_APPLICATION_INIT_PRIORITY);
