/*
 * Switch URL Player
 * ---------------------------------------------------------------
 * 一个带“网址前缀”功能的 Switch 自制视频播放器。
 *
 * 使用逻辑：
 *   1. 在设置里保存一个 URL 前缀，例如  http://192.168.1.100/电影/
 *   2. 每次想看视频，只输入短后缀，例如  电影01.mp4
 *   3. 程序自动拼成  http://192.168.1.100/电影/电影01.mp4 并播放
 *
 * 这样避免每次在 Switch 软键盘上敲一长串网址。
 *
 * 技术栈：libnx + FFmpeg(libavformat/libavcodec/libswscale/libswresample)
 * 视频渲染到 framebuffer，音频走 audout。
 *
 * 按键：
 *   菜单： A 播放 / X 编辑前缀 / Y 编辑后缀默认目录 / + 退出
 *   播放： A 暂停/继续 / L R 快退快进(10s) / 上下 音量 / B 或 + 停止
 */

#include <switch.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <inttypes.h>

#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libavutil/avutil.h>
#include <libavutil/imgutils.h>
#include <libavutil/opt.h>
#include <libavutil/time.h>
#include <libswscale/swscale.h>
#include <libswresample/swresample.h>

/* 兼容宏：新版 libnx 按键常量改名为 HidNpadButton_* */
#define KEY_A    HidNpadButton_A
#define KEY_B    HidNpadButton_B
#define KEY_X    HidNpadButton_X
#define KEY_Y    HidNpadButton_Y
#define KEY_PLUS HidNpadButton_Plus

/* ---------------- 配置 ---------------- */
#define CFG_DIR   "sdmc:/switch/urlplayer"
#define CFG_FILE  CFG_DIR "/config.txt"
#define PREFIX_LEN 1024
#define SUFFIX_LEN 1024
#define URL_LEN    (PREFIX_LEN + SUFFIX_LEN + 8)

static char g_prefix[PREFIX_LEN] = "http://192.168.1.100/Media/";

static void ensure_dir(void) {
    mkdir("sdmc:/switch", 0755);
    mkdir(CFG_DIR, 0755);
}

static void load_config(void) {
    FILE *f = fopen(CFG_FILE, "r");
    if (!f) return;
    char line[PREFIX_LEN];
    if (fgets(line, sizeof(line), f)) {
        line[strcspn(line, "\r\n")] = 0;
        if (line[0]) {
            strncpy(g_prefix, line, PREFIX_LEN - 1);
            g_prefix[PREFIX_LEN - 1] = 0;
        }
    }
    fclose(f);
}

static void save_config(void) {
    ensure_dir();
    FILE *f = fopen(CFG_FILE, "w");
    if (!f) return;
    fprintf(f, "%s\n", g_prefix);
    fclose(f);
}

/* 拼接前缀 + 后缀，自动处理中间的斜杠 */
static void build_url(const char *suffix, char *out, size_t outsz) {
    size_t plen = strlen(g_prefix);
    int need_slash = (plen > 0 && g_prefix[plen - 1] != '/' && suffix[0] != '/');
    snprintf(out, outsz, "%s%s%s", g_prefix, need_slash ? "/" : "", suffix);
}

/* ---------------- 软键盘输入 ---------------- */
static bool kb_input(const char *guide, const char *initial, char *buf, size_t bufsz) {
    SwkbdConfig kbd;
    if (R_FAILED(swkbdCreate(&kbd, 0))) return false;
    swkbdConfigMakePresetDefault(&kbd);
    swkbdConfigSetGuideText(&kbd, guide);
    if (initial && initial[0]) swkbdConfigSetInitialText(&kbd, initial);
    buf[0] = 0;
    Result rc = swkbdShow(&kbd, buf, bufsz);
    swkbdClose(&kbd);
    return R_SUCCEEDED(rc) && buf[0] != 0;
}

/* ---------------- 音频输出（audout，阻塞式简单实现） ---------------- */
static bool g_audio_ready = false;

static void audio_init(void) {
    if (g_audio_ready) return;
    if (R_SUCCEEDED(audoutInitialize())) {
        audoutStartAudioOut();
        g_audio_ready = true;
    }
}

static void audio_exit(void) {
    if (!g_audio_ready) return;
    audoutStopAudioOut();
    audoutExit();
    g_audio_ready = false;
}

/* 把一段 S16 stereo 48k PCM 送出去播放 */
static void audio_play(uint8_t *pcm, int bytes) {
    if (!g_audio_ready || bytes <= 0) return;
    AudioOutBuffer ab;
    memset(&ab, 0, sizeof(ab));
    ab.buffer = (u32 *)pcm;
    ab.buffer_size = bytes;
    AudioOutBuffer *released = NULL;
    u32 released_count = 0;
    if (R_FAILED(audoutPlayBuffer(&ab, &released))) return;
    audoutWaitPlayFinish(&released, &released_count, UINT64_MAX);
}

/* ---------------- 播放核心 ----------------
 * 新版 libnx 已移除旧的 gfxInitDefault/gfxGetFramebuffer，
 * 改用 NWindow + Framebuffer 软件渲染。菜单仍用 console，
 * 播放视频时退出 console，独占默认窗口创建 Framebuffer。
 */
static PadState g_pad;

#define VID_W 1280
#define VID_H 720

static void draw_black(Framebuffer *fb) {
    u32 stride;
    u8 *buf = (u8 *)framebufferBegin(fb, &stride);
    if (buf) memset(buf, 0, (size_t)stride * VID_H);
    framebufferEnd(fb);
}

static bool play_video(const char *url) {
    AVFormatContext *fmt = NULL;
    AVCodecContext *vctx = NULL, *actx = NULL;
    struct SwsContext *sws = NULL;
    SwrContext *swr = NULL;
    AVFrame *vframe = NULL, *aframe = NULL;
    AVPacket *pkt = NULL;
    uint8_t *rgb_data[4] = {NULL};
    int rgb_ls[4] = {0};
    bool ok = false;

    printf("Connecting:\n%s\n", url);

    avformat_network_init();

    /* 退出 console，独占默认窗口创建软件 framebuffer */
    consoleExit(NULL);
    NWindow *win = nwindowGetDefault();
    Framebuffer fb;
    if (R_FAILED(framebufferCreate(&fb, win, VID_W, VID_H, PIXEL_FORMAT_RGBA_8888, 2))) {
        printf("ERROR: cannot create framebuffer\n");
        consoleInit(NULL);
        return false;
    }
    framebufferMakeLinear(&fb);

    if (avformat_open_input(&fmt, url, NULL, NULL) < 0) {
        printf("ERROR: cannot open URL\n");
        framebufferClose(&fb);
        consoleInit(NULL);
        return false;
    }
    if (avformat_find_stream_info(fmt, NULL) < 0) {
        printf("ERROR: cannot read stream info\n");
        avformat_close_input(&fmt);
        framebufferClose(&fb);
        consoleInit(NULL);
        return false;
    }

    int vi = av_find_best_stream(fmt, AVMEDIA_TYPE_VIDEO, -1, -1, NULL, 0);
    int ai = av_find_best_stream(fmt, AVMEDIA_TYPE_AUDIO, -1, -1, NULL, 0);
    if (vi < 0 && ai < 0) {
        printf("ERROR: no video/audio stream\n");
        avformat_close_input(&fmt);
        framebufferClose(&fb);
        consoleInit(NULL);
        return false;
    }

    /* --- 视频解码器 --- */
    if (vi >= 0) {
        const AVCodec *dec = avcodec_find_decoder(fmt->streams[vi]->codecpar->codec_id);
        if (dec) {
            vctx = avcodec_alloc_context3(dec);
            avcodec_parameters_to_context(vctx, fmt->streams[vi]->codecpar);
            if (avcodec_open2(vctx, dec, NULL) < 0) {
                avcodec_free_context(&vctx);
            } else {
                sws = sws_getContext(vctx->width, vctx->height, vctx->pix_fmt,
                                     1280, 720, AV_PIX_FMT_RGBA,
                                     SWS_BILINEAR, NULL, NULL, NULL);
                vframe = av_frame_alloc();
                av_image_alloc(rgb_data, rgb_ls, 1280, 720, AV_PIX_FMT_RGBA, 1);
            }
        }
    }
    /* --- 音频解码器 + 重采样 --- */
    if (ai >= 0) {
        const AVCodec *dec = avcodec_find_decoder(fmt->streams[ai]->codecpar->codec_id);
        if (dec) {
            actx = avcodec_alloc_context3(dec);
            avcodec_parameters_to_context(actx, fmt->streams[ai]->codecpar);
            if (avcodec_open2(actx, dec, NULL) < 0) {
                avcodec_free_context(&actx);
            } else {
                AVChannelLayout out_layout = AV_CHANNEL_LAYOUT_STEREO;
                if (swr_alloc_set_opts2(&swr, &out_layout, AV_SAMPLE_FMT_S16, 48000,
                                        &actx->ch_layout, actx->sample_fmt,
                                        actx->sample_rate, 0, NULL) >= 0) {
                    if (swr_init(swr) < 0) { swr_free(&swr); }
                }
                aframe = av_frame_alloc();
                audio_init();
            }
        }
    }

    pkt = av_packet_alloc();
    double start = av_gettime_relative() / 1000000.0;
    bool paused = false, eof = false;
    ok = true;

    while (appletMainLoop()) {
        padUpdate(&g_pad);
        u64 kDown = padGetButtonsDown(&g_pad);
        if (kDown & KEY_PLUS) break;              /* 停止 */
        if (kDown & KEY_A) paused = !paused;
        if (paused) {
            svcSleepThread(40000000);
            continue;
        }

        int ret = av_read_frame(fmt, pkt);
        if (ret < 0) { eof = true; }
        else {
            if (pkt->stream_index == vi && vctx && sws) {
                avcodec_send_packet(vctx, pkt);
                while (avcodec_receive_frame(vctx, vframe) == 0) {
                    sws_scale(sws, (const uint8_t *const *)vframe->data,
                              vframe->linesize, 0, vctx->height,
                              rgb_data, rgb_ls);
                    u32 stride;
                    u8 *out = (u8 *)framebufferBegin(&fb, &stride);
                    if (out) {
                        u32 lines = (rgb_ls[0] < (int)stride) ? VID_H : 0;
                        for (unsigned y = 0; y < lines; y++) {
                            memcpy(out + (size_t)y * stride,
                                   rgb_data[0] + (size_t)y * rgb_ls[0], VID_W * 4);
                        }
                    }
                    framebufferEnd(&fb);

                    double pts = 0.0;
                    if (vframe->best_effort_timestamp != AV_NOPTS_VALUE)
                        pts = vframe->best_effort_timestamp * av_q2d(fmt->streams[vi]->time_base);
                    double now = av_gettime_relative() / 1000000.0 - start;
                    if (pts > now) svcSleepThread((u64)((pts - now) * 1000000000.0));
                }
            } else if (pkt->stream_index == ai && actx && swr) {
                avcodec_send_packet(actx, pkt);
                while (avcodec_receive_frame(actx, aframe) == 0) {
                    int out_samples = swr_get_out_samples(swr, aframe->nb_samples);
                    uint8_t *outbuf = NULL;
                    int out_ls = 0;
                    if (av_samples_alloc(&outbuf, &out_ls, 2, out_samples,
                                         AV_SAMPLE_FMT_S16, 0) < 0) break;
                    int got = swr_convert(swr, &outbuf, out_samples,
                                          (const uint8_t **)aframe->data, aframe->nb_samples);
                    if (got > 0) audio_play(outbuf, got * 2 * 2);
                    av_freep(&outbuf);
                }
            }
            av_packet_unref(pkt);
        }
        if (eof) break;
    }

    /* --- 清理 --- */
    av_packet_free(&pkt);
    if (vframe) av_frame_free(&vframe);
    if (aframe) av_frame_free(&aframe);
    if (rgb_data[0]) av_freep(&rgb_data[0]);
    if (sws) sws_freeContext(sws);
    if (swr) swr_free(&swr);
    if (vctx) avcodec_free_context(&vctx);
    if (actx) avcodec_free_context(&actx);
    avformat_close_input(&fmt);
    audio_exit();
    draw_black(&fb);
    framebufferClose(&fb);
    consoleInit(NULL);   /* 恢复菜单 console */
    return ok;
}

/* ---------------- 菜单 ---------------- */
int main(int argc, char **argv) {
    consoleInit(NULL);
    padInitializeDefault(&g_pad);
    load_config();

    while (appletMainLoop()) {
        padUpdate(&g_pad);
        u64 kDown = padGetButtonsDown(&g_pad);

        consoleClear();
        printf("===== Switch URL Player =====\n\n");
        printf("URL prefix:\n  %s\n\n", g_prefix);
        printf("A  Play  (enter short suffix)\n");
        printf("X  Edit URL prefix\n");
        printf("Y  Reset prefix to default\n");
        printf("+  Exit\n\n");
        printf("Config: %s\n", CFG_FILE);
        consoleUpdate(NULL);

        if (kDown & KEY_A) {
            char suffix[SUFFIX_LEN];
            if (kb_input("Input file name (e.g. movie01.mp4)", "", suffix, sizeof(suffix))) {
                char url[URL_LEN];
                build_url(suffix, url, sizeof(url));
                play_video(url);   /* 内部会退出/恢复 console */
            }
        } else if (kDown & KEY_X) {
            char np[PREFIX_LEN];
            if (kb_input("Input URL prefix (e.g. http://192.168.1.10/Movies/)",
                         g_prefix, np, sizeof(np))) {
                strncpy(g_prefix, np, PREFIX_LEN - 1);
                g_prefix[PREFIX_LEN - 1] = 0;
                save_config();
            }
        } else if (kDown & KEY_Y) {
            strcpy(g_prefix, "http://192.168.1.100/Media/");
            save_config();
        } else if (kDown & KEY_PLUS) {
            break;
        }
    }

    consoleExit(NULL);
    return 0;
}
