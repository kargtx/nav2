/* Linux usbfs replacement for nbt_carplay cp_usb.h (0x52 vendor request + mux + CDC NCM). */
#ifndef NBT_CARPLAY_USB_H
#define NBT_CARPLAY_USB_H

#include <stdint.h>

struct usb_pipe {
    int fd;
    uint8_t ep;
    unsigned size;
    int in;
    unsigned status;
};

struct usb {
    int fd;
    unsigned bus, dev;
    struct usb_pipe mux_in, mux_out, ncm_in, ncm_out, ncm_int;
    unsigned cfg, mux_ifc, ncm_ctrl, ncm_data, ncm_alt;
    unsigned ntb_in;
    int have_int;
    unsigned char mac[6];
    int have_mac;
};

int usb_open(struct usb* u, unsigned wait_s);
int usb_xfer(struct usb_pipe* p, void* data, unsigned n, unsigned ms, unsigned* actual);
int usb_gone(void);
void usb_close(struct usb* u);

#endif
