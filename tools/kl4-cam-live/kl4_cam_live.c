// V4L2 packed MIPI RAW10 (pGAA=GBRG / pgAA=GRBG) -> half-res RGB24 stdout streamer
#include <errno.h>
#include <fcntl.h>
#include <linux/videodev2.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#define NBUF 4

struct buf {
    void *ptr;
    size_t len;
};

static inline uint8_t clip8(int v) {
    if (v < 0) return 0;
    if (v > 255) return 255;
    return (uint8_t)v;
}

int main(int argc, char **argv) {
    const char *dev = argc > 1 ? argv[1] : "/dev/video3";
    int max_frames = argc > 2 ? atoi(argv[2]) : 0;
    int width = argc > 3 ? atoi(argv[3]) : 1632;
    int height = argc > 4 ? atoi(argv[4]) : 1224;
    const char *fcc = argc > 5 ? argv[5] : "pGAA";
    int bl = argc > 6 ? atoi(argv[6]) : 16;

    int is_grbg = (strcmp(fcc, "pgAA") == 0);
    if (strlen(fcc) != 4 || (!is_grbg && strcmp(fcc, "pGAA") != 0)) {
        fprintf(stderr, "unsupported fourcc: %s (expected pGAA or pgAA)\n", fcc);
        return 1;
    }

    int fd = open(dev, O_RDWR);
    if (fd < 0) { perror("open"); return 1; }

    struct v4l2_format fmt = {0};
    fmt.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    fmt.fmt.pix.width = width;
    fmt.fmt.pix.height = height;
    fmt.fmt.pix.pixelformat = v4l2_fourcc(fcc[0], fcc[1], fcc[2], fcc[3]);
    if (ioctl(fd, VIDIOC_S_FMT, &fmt) < 0) { perror("S_FMT"); return 1; }
    unsigned int stride = fmt.fmt.pix.bytesperline;
    int W = fmt.fmt.pix.width;
    int H = fmt.fmt.pix.height;
    int HW = W / 2;
    int HH = H / 2;
    fprintf(stderr, "kl4_cam_live: %dx%d %s stride=%u bl=%d\n", W, H, fcc, stride, bl);

    struct v4l2_requestbuffers req = {0};
    req.count = NBUF;
    req.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    req.memory = V4L2_MEMORY_MMAP;
    if (ioctl(fd, VIDIOC_REQBUFS, &req) < 0) { perror("REQBUFS"); return 1; }

    struct buf bufs[NBUF];
    for (unsigned i = 0; i < req.count; i++) {
        struct v4l2_buffer b = {0};
        b.type = req.type; b.memory = req.memory; b.index = i;
        if (ioctl(fd, VIDIOC_QUERYBUF, &b) < 0) { perror("QUERYBUF"); return 1; }
        bufs[i].len = b.length;
        bufs[i].ptr = mmap(NULL, b.length, PROT_READ | PROT_WRITE, MAP_SHARED, fd, b.m.offset);
        if (bufs[i].ptr == MAP_FAILED) { perror("mmap"); return 1; }
        if (ioctl(fd, VIDIOC_QBUF, &b) < 0) { perror("QBUF"); return 1; }
    }

    enum v4l2_buf_type type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    if (ioctl(fd, VIDIOC_STREAMON, &type) < 0) { perror("STREAMON"); return 1; }

    size_t out_sz = (size_t)HW * HH * 3;
    uint8_t *rgb = malloc(out_sz);
    if (!rgb) return 1;

    int count = 0;
    float gain = 1.0f;
    while (max_frames <= 0 || count < max_frames) {
        struct v4l2_buffer b = {0};
        b.type = type; b.memory = V4L2_MEMORY_MMAP;
        if (ioctl(fd, VIDIOC_DQBUF, &b) < 0) {
            if (errno == EINTR) continue;
            perror("DQBUF"); break;
        }
        const uint8_t *src = bufs[b.index].ptr;

        uint64_t sr = 0, sg = 0, sb = 0, sn = 0;
        for (int y = 0; y < H; y += 8) {
            const uint8_t *r0 = src + y * stride;
            const uint8_t *r1 = src + (y + 1) * stride;
            for (int x = 0; x < W; x += 8) {
                int off = (x / 4) * 5;
                int p00 = r0[off] > bl ? r0[off] - bl : 0;
                int p01 = r0[off + 1] > bl ? r0[off + 1] - bl : 0;
                int p10 = r1[off] > bl ? r1[off] - bl : 0;
                int p11 = r1[off + 1] > bl ? r1[off + 1] - bl : 0;
                if (is_grbg) {
                    sr += p01; sg += (p00 + p11) >> 1; sb += p10;
                } else {
                    sr += p10; sg += (p00 + p11) >> 1; sb += p01;
                }
                sn++;
            }
        }
        float mr = (float)sr / (sn ? sn : 1) + 1.0f;
        float mg = (float)sg / (sn ? sn : 1) + 1.0f;
        float mb = (float)sb / (sn ? sn : 1) + 1.0f;
        float avg = (mr + mg + mb) / 3.0f;
        float target = 90.0f / (avg > 1.0f ? avg : 1.0f);
        if (target > 16.0f) target = 16.0f;
        if (target < 0.5f) target = 0.5f;
        gain = gain * 0.8f + target * 0.2f;
        int gr_i = (int)(gain * (avg / mr) * 256.0f);
        int gg_i = (int)(gain * (avg / mg) * 256.0f);
        int gb_i = (int)(gain * (avg / mb) * 256.0f);

        uint8_t *dst = rgb;
        for (int y = 0; y < H; y += 2) {
            const uint8_t *r0 = src + y * stride;
            const uint8_t *r1 = src + (y + 1) * stride;
            for (int x = 0; x < W; x += 4) {
                int off = (x / 4) * 5;
                int a0 = r0[off]     > bl ? r0[off]     - bl : 0;
                int b0 = r0[off + 1] > bl ? r0[off + 1] - bl : 0;
                int a1 = r0[off + 2] > bl ? r0[off + 2] - bl : 0;
                int b1 = r0[off + 3] > bl ? r0[off + 3] - bl : 0;
                int c0 = r1[off]     > bl ? r1[off]     - bl : 0;
                int d0 = r1[off + 1] > bl ? r1[off + 1] - bl : 0;
                int c1 = r1[off + 2] > bl ? r1[off + 2] - bl : 0;
                int d1 = r1[off + 3] > bl ? r1[off + 3] - bl : 0;
                if (is_grbg) {
                    /* row0: G R G R, row1: B G B G */
                    *dst++ = clip8((b0 * gr_i) >> 8);
                    *dst++ = clip8((((a0 + d0) >> 1) * gg_i) >> 8);
                    *dst++ = clip8((c0 * gb_i) >> 8);
                    *dst++ = clip8((b1 * gr_i) >> 8);
                    *dst++ = clip8((((a1 + d1) >> 1) * gg_i) >> 8);
                    *dst++ = clip8((c1 * gb_i) >> 8);
                } else {
                    /* row0: G B G B, row1: R G R G */
                    *dst++ = clip8((c0 * gr_i) >> 8);
                    *dst++ = clip8((((a0 + d0) >> 1) * gg_i) >> 8);
                    *dst++ = clip8((b0 * gb_i) >> 8);
                    *dst++ = clip8((c1 * gr_i) >> 8);
                    *dst++ = clip8((((a1 + d1) >> 1) * gg_i) >> 8);
                    *dst++ = clip8((b1 * gb_i) >> 8);
                }
            }
        }
        if (ioctl(fd, VIDIOC_QBUF, &b) < 0) { perror("QBUF"); break; }
        ssize_t rem = (ssize_t)out_sz;
        const uint8_t *p = rgb;
        while (rem > 0) {
            ssize_t w = write(STDOUT_FILENO, p, rem);
            if (w <= 0) { goto done; }
            p += w; rem -= w;
        }
        count++;
    }
done:
    ioctl(fd, VIDIOC_STREAMOFF, &type);
    free(rgb);
    close(fd);
    return 0;
}
