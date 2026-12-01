/* Linux usbfs implementation of nbt_carplay USB discovery (0xC0/0x52, ff/fe/02 mux, 02/0d NCM). */
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/usbdevice_fs.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <unistd.h>

#include "cp.h"
#include "cp_usb.h"

#define APPLE_VID 0x05AC

static volatile int g_gone = 0;

int usb_gone(void) {
    return g_gone;
}

static int read_sysfs_str(const char* path, char* out, size_t max_len) {
    FILE* f = fopen(path, "rb");
    if (!f) return -1;
    size_t n = fread(out, 1, max_len - 1, f);
    fclose(f);
    out[n] = 0;
    while (n > 0 && (out[n - 1] == '\n' || out[n - 1] == '\r')) out[--n] = 0;
    return 0;
}

static int read_sysfs_hex(const char* path, unsigned* out) {
    char b[32];
    if (read_sysfs_str(path, b, sizeof(b)) < 0) return -1;
    *out = (unsigned)strtoul(b, 0, 16);
    return 0;
}

static int read_sysfs_dec(const char* path, unsigned* out) {
    char b[32];
    if (read_sysfs_str(path, b, sizeof(b)) < 0) return -1;
    *out = (unsigned)strtoul(b, 0, 10);
    return 0;
}

static int read_sysfs_bytes(const char* path, unsigned char* buf, size_t max_len) {
    FILE* f = fopen(path, "rb");
    if (!f) return -1;
    size_t n = fread(buf, 1, max_len, f);
    fclose(f);
    return (int)n;
}

static int find_apple_dev(char* out_port, size_t port_sz, unsigned* out_bus, unsigned* out_dev,
                          unsigned* out_cur_cfg, unsigned char* desc, int* desc_len) {
    DIR* d = opendir("/sys/bus/usb/devices");
    if (!d) return -1;
    struct dirent* e;
    while ((e = readdir(d)) != 0) {
        const char* name = e->d_name;
        if (name[0] < '0' || name[0] > '9' || strchr(name, ':') || !strchr(name, '-')) continue;
        char p[256];
        unsigned vid = 0, bus = 0, dev = 0, cfg = 0;
        snprintf(p, sizeof(p), "/sys/bus/usb/devices/%s/idVendor", name);
        if (read_sysfs_hex(p, &vid) < 0 || vid != APPLE_VID) continue;
        snprintf(p, sizeof(p), "/sys/bus/usb/devices/%s/busnum", name);
        if (read_sysfs_dec(p, &bus) < 0) continue;
        snprintf(p, sizeof(p), "/sys/bus/usb/devices/%s/devnum", name);
        if (read_sysfs_dec(p, &dev) < 0) continue;
        snprintf(p, sizeof(p), "/sys/bus/usb/devices/%s/bConfigurationValue", name);
        read_sysfs_dec(p, &cfg);
        snprintf(p, sizeof(p), "/sys/bus/usb/devices/%s/descriptors", name);
        int n = read_sysfs_bytes(p, desc, 8192);
        if (n < 18) continue;
        snprintf(out_port, port_sz, "%s", name);
        *out_bus = bus;
        *out_dev = dev;
        *out_cur_cfg = cfg;
        *desc_len = n;
        closedir(d);
        return 0;
    }
    closedir(d);
    return -1;
}

static int parse_carplay_cfg(struct usb* u, const unsigned char* d, int len,
                             uint8_t* mux_in_ep, uint8_t* mux_out_ep,
                             uint8_t* ncm_in_ep, uint8_t* ncm_out_ep,
                             uint8_t* ncm_int_ep, uint8_t* mac_str_idx) {
    int pos = d[0];
    unsigned cur_cfg = 0;
    int in_mux = 0, in_ncm_ctrl = 0, in_ncm_data_alt1 = 0;

    unsigned best_cfg = 0;
    unsigned best_mux_ifc = 0, best_ncm_ctrl = 0, best_ncm_data = 0;
    uint8_t b_mux_in = 0, b_mux_out = 0, b_ncm_in = 0, b_ncm_out = 0, b_ncm_int = 0, b_mac_idx = 0;

    unsigned cur_mux_ifc = 0, cur_ncm_ctrl = 0, cur_ncm_data = 0;
    uint8_t c_mux_in = 0, c_mux_out = 0, c_ncm_in = 0, c_ncm_out = 0, c_ncm_int = 0, c_mac_idx = 0;
    int has_mux = 0, has_ncm = 0;

    while (pos + 2 <= len) {
        const uint8_t blen = d[pos];
        const uint8_t btype = d[pos + 1];
        if (blen < 2 || pos + blen > len) break;

        if (btype == 2 && blen >= 6) {
            if (has_mux && has_ncm) {
                best_cfg = cur_cfg;
                best_mux_ifc = cur_mux_ifc;
                best_ncm_ctrl = cur_ncm_ctrl;
                best_ncm_data = cur_ncm_data;
                b_mux_in = c_mux_in;
                b_mux_out = c_mux_out;
                b_ncm_in = c_ncm_in;
                b_ncm_out = c_ncm_out;
                b_ncm_int = c_ncm_int;
                b_mac_idx = c_mac_idx;
            }
            cur_cfg = d[pos + 5];
            has_mux = has_ncm = 0;
            in_mux = in_ncm_ctrl = in_ncm_data_alt1 = 0;
            c_mux_in = c_mux_out = c_ncm_in = c_ncm_out = c_ncm_int = c_mac_idx = 0;
        } else if (btype == 4 && blen >= 9) {
            const unsigned ifn = d[pos + 2];
            const unsigned alt = d[pos + 3];
            const unsigned cls = d[pos + 5];
            const unsigned sub = d[pos + 6];
            const unsigned pro = d[pos + 7];
            in_mux = in_ncm_ctrl = in_ncm_data_alt1 = 0;
            if (cls == 0xff && sub == 0xfe && pro == 0x02) {
                in_mux = 1;
                cur_mux_ifc = ifn;
                has_mux = 1;
            } else if (cls == 0x02 && sub == 0x0d) {
                in_ncm_ctrl = 1;
                cur_ncm_ctrl = ifn;
            } else if (cls == 0x0a && alt == 1) {
                in_ncm_data_alt1 = 1;
                cur_ncm_data = ifn;
            }
        } else if (btype == 0x24 && blen >= 4 && in_ncm_ctrl && d[pos + 2] == 0x0f) {
            c_mac_idx = d[pos + 3];
        } else if (btype == 5 && blen >= 7) {
            const uint8_t ep = d[pos + 2];
            const uint8_t xfer = d[pos + 3] & 0x03;
            if (in_mux && xfer == 2) {
                if ((ep & 0x80) && !c_mux_in) c_mux_in = ep;
                if (!(ep & 0x80) && !c_mux_out) c_mux_out = ep;
            } else if (in_ncm_ctrl && xfer == 3 && (ep & 0x80) && !c_ncm_int) {
                c_ncm_int = ep;
            } else if (in_ncm_data_alt1 && xfer == 2) {
                if ((ep & 0x80) && !c_ncm_in) c_ncm_in = ep;
                if (!(ep & 0x80) && !c_ncm_out) c_ncm_out = ep;
                if (c_ncm_in && c_ncm_out) has_ncm = 1;
            }
        }
        pos += blen;
    }
    if (has_mux && has_ncm) {
        best_cfg = cur_cfg;
        best_mux_ifc = cur_mux_ifc;
        best_ncm_ctrl = cur_ncm_ctrl;
        best_ncm_data = cur_ncm_data;
        b_mux_in = c_mux_in;
        b_mux_out = c_mux_out;
        b_ncm_in = c_ncm_in;
        b_ncm_out = c_ncm_out;
        b_ncm_int = c_ncm_int;
        b_mac_idx = c_mac_idx;
    }

    if (!best_cfg || !b_mux_in || !b_mux_out || !b_ncm_in || !b_ncm_out) return -1;
    u->cfg = best_cfg;
    u->mux_ifc = best_mux_ifc;
    u->ncm_ctrl = best_ncm_ctrl;
    u->ncm_data = best_ncm_data;
    *mux_in_ep = b_mux_in;
    *mux_out_ep = b_mux_out;
    *ncm_in_ep = b_ncm_in;
    *ncm_out_ep = b_ncm_out;
    *ncm_int_ep = b_ncm_int;
    *mac_str_idx = b_mac_idx;
    return 0;
}

static int ctrl_xfer(int fd, uint8_t req_type, uint8_t req, uint16_t val, uint16_t idx, void* data, uint16_t len) {
    struct usbdevfs_ctrltransfer x;
    memset(&x, 0, sizeof(x));
    x.bRequestType = req_type;
    x.bRequest = req;
    x.wValue = val;
    x.wIndex = idx;
    x.wLength = len;
    x.timeout = 1000;
    x.data = data;
    return ioctl(fd, USBDEVFS_CONTROL, &x);
}

static void detach_and_claim(int fd, unsigned ifc) {
    struct usbdevfs_ioctl cmd;
    memset(&cmd, 0, sizeof(cmd));
    cmd.ifno = (int)ifc;
    cmd.ioctl_code = USBDEVFS_DISCONNECT;
    ioctl(fd, USBDEVFS_IOCTL, &cmd);
    ioctl(fd, USBDEVFS_CLAIMINTERFACE, &ifc);
}

static void read_mac_string(struct usb* u, uint8_t idx) {
    unsigned char raw[64];
    if (!idx) return;
    int n = ctrl_xfer(u->fd, 0x80, 0x06, (uint16_t)((3 << 8) | idx), 0x0409, raw, sizeof(raw));
    if (n < 26 || raw[1] != 3) return;
    char hex[13];
    for (int i = 0; i < 12; ++i) hex[i] = (char)raw[2 + i * 2];
    hex[12] = 0;
    for (int i = 0; i < 6; ++i) {
        unsigned v = 0;
        if (sscanf(hex + i * 2, "%2x", &v) != 1) return;
        u->mac[i] = (unsigned char)v;
    }
    u->have_mac = 1;
    say("usb: NCM MAC %s", hex);
}

static void setup_ncm_params(struct usb* u) {
    unsigned char p[28], v[4];
    unsigned in_max = 0;
    u->ntb_in = 16384;
    int n = ctrl_xfer(u->fd, 0xa1, 0x80, 0, (uint16_t)u->ncm_ctrl, p, sizeof(p));
    if (n >= 28) {
        in_max = get32le(p + 4);
        say("usb: NCM formats %04x in_max=%u", get16le(p + 2), in_max);
        if (get16le(p + 2) & 2) {
            int r = ctrl_xfer(u->fd, 0x21, 0x84, 0, (uint16_t)u->ncm_ctrl, v, 0);
            say("usb: NCM 16-bit format: %s", r >= 0 ? "set" : strerror(errno));
        }
        if (in_max && in_max < u->ntb_in) u->ntb_in = in_max;
    }
    put32le(v, u->ntb_in);
    ctrl_xfer(u->fd, 0x21, 0x86, 0, (uint16_t)u->ncm_ctrl, v, 4);
}

int usb_open(struct usb* u, unsigned wait_s) {
    char port[64], devpath[96];
    unsigned char desc[8192];
    unsigned bus = 0, dev = 0, cur_cfg = 0;
    int desc_len = 0;
    uint8_t mux_in = 0, mux_out = 0, ncm_in = 0, ncm_out = 0, ncm_int = 0, mac_idx = 0;

    memset(u, 0, sizeof(*u));
    u->fd = -1;
    g_gone = 0;

    say("usb: waiting up to %u s for an iPhone", wait_s);
    unsigned waited = 0;
    while (!g_stop && waited < wait_s * 5) {
        if (find_apple_dev(port, sizeof(port), &bus, &dev, &cur_cfg, desc, &desc_len) == 0) break;
        usleep(200000);
        ++waited;
    }
    if (desc_len < 18) {
        say("usb: no iPhone found");
        return -1;
    }

    snprintf(devpath, sizeof(devpath), "/dev/bus/usb/%03u/%03u", bus, dev);
    chmod(devpath, 0600);
    u->fd = open(devpath, O_RDWR | O_CLOEXEC);
    if (u->fd < 0) {
        say("usb: open %s failed: %s", devpath, strerror(errno));
        return -1;
    }

    if (parse_carplay_cfg(u, desc, desc_len, &mux_in, &mux_out, &ncm_in, &ncm_out, &ncm_int, &mac_idx) < 0) {
        unsigned char b = 0;
        say("usb: sending CarPlay vendor request (0xC0/0x52) to %s", port);
        int rc = ctrl_xfer(u->fd, 0xC0, 0x52, 0, 4, &b, 1);
        say("usb: 0x52 returned %d", rc);
        close(u->fd);
        u->fd = -1;

        for (unsigned t = 0; t < 75 && !g_stop; ++t) {
            usleep(200000);
            unsigned nb = 0, nd = 0, nc = 0;
            int ndl = 0;
            if (find_apple_dev(port, sizeof(port), &nb, &nd, &nc, desc, &ndl) == 0 &&
                (nb != bus || nd != dev || ndl != desc_len)) {
                if (parse_carplay_cfg(u, desc, ndl, &mux_in, &mux_out, &ncm_in, &ncm_out, &ncm_int, &mac_idx) == 0) {
                    bus = nb;
                    dev = nd;
                    cur_cfg = nc;
                    desc_len = ndl;
                    break;
                }
            }
        }
        if (!u->cfg) {
            say("usb: no CarPlay configuration (mux + NCM) after 0x52");
            return -1;
        }
        snprintf(devpath, sizeof(devpath), "/dev/bus/usb/%03u/%03u", bus, dev);
        chmod(devpath, 0600);
        u->fd = open(devpath, O_RDWR | O_CLOEXEC);
        if (u->fd < 0) return -1;
    }

    u->bus = bus;
    u->dev = dev;
    say("usb: CarPlay cfg=%u (cur=%u) mux_if=%u ncm=%u/%u", u->cfg, cur_cfg, u->mux_ifc, u->ncm_ctrl, u->ncm_data);

    if (cur_cfg != u->cfg) {
        for (unsigned ifc = 0; ifc < 16; ++ifc) {
            struct usbdevfs_ioctl cmd;
            memset(&cmd, 0, sizeof(cmd));
            cmd.ifno = (int)ifc;
            cmd.ioctl_code = USBDEVFS_DISCONNECT;
            ioctl(u->fd, USBDEVFS_IOCTL, &cmd);
        }
        unsigned cfg_arg = u->cfg;
        if (ioctl(u->fd, USBDEVFS_SETCONFIGURATION, &cfg_arg) < 0) {
            say("usb: SETCONFIGURATION(%u) warning: %s", u->cfg, strerror(errno));
        }
        usleep(100000);
    }

    detach_and_claim(u->fd, u->mux_ifc);
    detach_and_claim(u->fd, u->ncm_ctrl);
    detach_and_claim(u->fd, u->ncm_data);

    read_mac_string(u, mac_idx);
    if (!u->have_mac) {
        cp_random(u->mac, 6);
        u->mac[0] = (unsigned char)((u->mac[0] & 0xfe) | 0x02);
    }

    setup_ncm_params(u);

    struct usbdevfs_setinterface setif;
    setif.interface = u->ncm_data;
    setif.altsetting = 1;
    if (ioctl(u->fd, USBDEVFS_SETINTERFACE, &setif) < 0) {
        say("usb: SETINTERFACE(%u, 1) failed: %s", u->ncm_data, strerror(errno));
        usb_close(u);
        return -1;
    }

    u->mux_in.fd = u->fd;
    u->mux_in.ep = mux_in;
    u->mux_in.in = 1;
    u->mux_in.size = 16384;

    u->mux_out.fd = u->fd;
    u->mux_out.ep = mux_out;
    u->mux_out.in = 0;
    u->mux_out.size = 16384;

    u->ncm_in.fd = u->fd;
    u->ncm_in.ep = ncm_in;
    u->ncm_in.in = 1;
    u->ncm_in.size = u->ntb_in + 2048;

    u->ncm_out.fd = u->fd;
    u->ncm_out.ep = ncm_out;
    u->ncm_out.in = 0;
    u->ncm_out.size = u->ntb_in + 2048;

    if (ncm_int) {
        u->ncm_int.fd = u->fd;
        u->ncm_int.ep = ncm_int;
        u->ncm_int.in = 1;
        u->ncm_int.size = 64;
        u->have_int = 1;
    }

    say("usb: ready (mux %02x/%02x, ncm %02x/%02x)", mux_in, mux_out, ncm_in, ncm_out);
    return 0;
}

int usb_xfer(struct usb_pipe* p, void* data, unsigned n, unsigned ms, unsigned* actual) {
    struct usbdevfs_bulktransfer x;
    *actual = 0;
    if (!p || p->fd < 0 || g_gone) return ENODEV;
    memset(&x, 0, sizeof(x));
    x.ep = p->ep;
    x.len = n;
    x.timeout = ms;
    x.data = data;
    int rc = ioctl(p->fd, USBDEVFS_BULK, &x);
    if (rc < 0) {
        int err = errno;
        p->status = (unsigned)err;
        if (err == ENODEV || err == ESHUTDOWN || err == EBADF) g_gone = 1;
        return err;
    }
    p->status = 0;
    *actual = (unsigned)rc;
    return 0;
}

void usb_close(struct usb* u) {
    if (u && u->fd >= 0) {
        close(u->fd);
        u->fd = -1;
    }
}
