// Готовит собственные ролики для проверок плеера.
//   make_video <файл> <секунд> [--size 640x360] [--rate 1500] [--codec mpeg4|h264_mf|...]
//              [--audio rus,eng] [--subs rus] [--front] [--noise 40] [--raw]
// --codec none — только звук; --raw — кадры RGB24 приходят на стандартный ввод.
// В верхней полосе каждого кадра двоичным кодом записан его номер (16 клеток, белая — единица),
// поэтому по снимку видно, какое место фильма сейчас на экране. Кадров в секунду всегда 25.
#pragma warning(push, 0)
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/channel_layout.h>
#include <libavutil/opt.h>
}
#pragma warning(pop)

#include <fcntl.h>
#include <io.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#pragma warning(disable : 4996 4244)

namespace {

constexpr int kFps = 25;
constexpr int kCells = 16;

[[noreturn]] void die(const char *what, int code = 0)
{
    char text[128] = "";
    if (code < 0)
        av_strerror(code, text, sizeof text);
    std::fprintf(stderr, "make_video: %s %s\n", what, text);
    std::exit(1);
}

int ok(int code, const char *what)
{
    if (code < 0)
        die(what, code);
    return code;
}

std::vector<std::string> split(const std::string &s)
{
    std::vector<std::string> out;
    size_t from = 0;
    while (from < s.size()) {
        const size_t comma = std::min(s.find(',', from), s.size());
        out.push_back(s.substr(from, comma - from));
        from = comma + 1;
    }
    return out;
}

struct Track {
    AVStream *stream = nullptr;
    AVCodecContext *codec = nullptr;
    AVFrame *frame = nullptr;
    int64_t next = 0;
};

Track addTrack(AVFormatContext *out, const AVCodec *codec)
{
    if (!codec)
        die("нет такого кодировщика");
    Track t;
    t.codec = avcodec_alloc_context3(codec);
    t.stream = avformat_new_stream(out, nullptr);
    if (out->oformat->flags & AVFMT_GLOBALHEADER)
        t.codec->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
    return t;
}

void drain(AVFormatContext *out, Track &t, const AVFrame *frame)
{
    ok(avcodec_send_frame(t.codec, frame), "кодирование");
    AVPacket *p = av_packet_alloc();
    while (avcodec_receive_packet(t.codec, p) >= 0) {
        av_packet_rescale_ts(p, t.codec->time_base, t.stream->time_base);
        p->stream_index = t.stream->index;
        ok(av_interleaved_write_frame(out, p), "запись");
    }
    av_packet_free(&p);
}

void paint(AVFrame *f, int64_t n, int noise, unsigned &seed)
{
    const int w = f->width, h = f->height, band = h / 3, cell = w / kCells;
    for (int y = 0; y < h; ++y) {
        uint8_t *row = f->data[0] + y * f->linesize[0];
        for (int x = 0; x < w; ++x) {
            if (y < band) {
                const int bit = kCells - 1 - std::min(kCells - 1, x / cell);
                row[x] = (n >> bit) & 1 ? 225 : 25;
            } else {
                seed = seed * 1664525u + 1013904223u;
                const int wave = int(40 * std::sin((x + n * 3) * 0.03) + 30 * std::sin((y - n) * 0.05));
                row[x] = uint8_t(std::clamp(110 + wave + (noise ? int(seed >> 24) % (2 * noise) - noise : 0), 16, 235));
            }
        }
    }
    for (int p = 1; p < 3; ++p)
        for (int y = 0; y < h / 2; ++y)
            std::memset(f->data[p] + y * f->linesize[p], y < band / 2 ? 128 : (p == 1 ? 105 + int(n / 5 % 40) : 150 - int(n / 7 % 40)), size_t(w / 2));
}

// Кадр RGB24 со стандартного ввода.
bool readFrame(AVFrame *f)
{
    const int w = f->width, h = f->height;
    static std::vector<uint8_t> rgb;
    rgb.resize(size_t(w) * size_t(h) * 3);
    if (std::fread(rgb.data(), 1, rgb.size(), stdin) != rgb.size())
        return false;
    const auto byte = [](double v) { return uint8_t(std::clamp(v, 0.0, 255.0)); };
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const uint8_t *p = &rgb[(size_t(y) * size_t(w) + size_t(x)) * 3];
            f->data[0][y * f->linesize[0] + x] = byte(16 + 0.257 * p[0] + 0.504 * p[1] + 0.098 * p[2]);
            if (y % 2 == 0 && x % 2 == 0) {
                f->data[1][y / 2 * f->linesize[1] + x / 2] = byte(128 - 0.148 * p[0] - 0.291 * p[1] + 0.439 * p[2]);
                f->data[2][y / 2 * f->linesize[2] + x / 2] = byte(128 + 0.439 * p[0] - 0.368 * p[1] - 0.071 * p[2]);
            }
        }
    return true;
}

} // namespace

int main(int argc, char **argv)
{
    if (argc < 3)
        die("нужны имя файла и длительность");
    const std::string path = argv[1];
    const int seconds = std::atoi(argv[2]);
    int width = 640, height = 360, rate = 1500, noise = 24;
    std::string codec = "mpeg4";
    std::vector<std::string> audio, subs;
    bool front = false, raw = false;
    for (int i = 3; i < argc; ++i) {
        const std::string a = argv[i], v = i + 1 < argc ? argv[i + 1] : "";
        if (a == "--front" || a == "--raw") {
            (a == "--raw" ? raw : front) = true;
            continue;
        }
        ++i;
        if (a == "--size")
            std::sscanf(v.c_str(), "%dx%d", &width, &height);
        else if (a == "--rate")
            rate = std::atoi(v.c_str());
        else if (a == "--codec")
            codec = v;
        else if (a == "--audio")
            audio = split(v);
        else if (a == "--subs")
            subs = split(v);
        else if (a == "--noise")
            noise = std::atoi(v.c_str());
        else
            die("незнакомый параметр");
    }

    if (raw)
        _setmode(_fileno(stdin), _O_BINARY);
    av_log_set_level(AV_LOG_ERROR);
    AVFormatContext *out = nullptr;
    ok(avformat_alloc_output_context2(&out, nullptr, nullptr, path.c_str()), "формат");

    Track video;
    if (codec != "none") {
        video = addTrack(out, avcodec_find_encoder_by_name(codec.c_str()));
        video.codec->width = width;
        video.codec->height = height;
        video.codec->time_base = {1, kFps};
        video.codec->framerate = {kFps, 1};
        video.codec->gop_size = kFps * 2;
        video.codec->pix_fmt = codec.ends_with("_mf") ? AV_PIX_FMT_NV12 : AV_PIX_FMT_YUV420P;
        video.codec->bit_rate = int64_t(rate) * 1000;
        if (codec == "hevc_mf" || codec == "av1_mf") // такие кодировщики есть только у видеокарты
            av_opt_set_int(video.codec->priv_data, "hw_encoding", 1, 0);
        ok(avcodec_open2(video.codec, nullptr, nullptr), "кодировщик видео");
        avcodec_parameters_from_context(video.stream->codecpar, video.codec);
        video.stream->time_base = video.codec->time_base;
        video.stream->avg_frame_rate = {kFps, 1};
    }

    std::vector<Track> sounds;
    for (const std::string &language : audio) {
        const bool mp4 = path.ends_with(".m4a") || path.ends_with(".mp4");
        Track t = addTrack(out, avcodec_find_encoder(mp4 ? AV_CODEC_ID_AAC : AV_CODEC_ID_AC3));
        t.codec->sample_rate = 48000;
        t.codec->sample_fmt = AV_SAMPLE_FMT_FLTP;
        t.codec->bit_rate = 128000;
        av_channel_layout_default(&t.codec->ch_layout, 2);
        t.codec->time_base = {1, 48000};
        ok(avcodec_open2(t.codec, nullptr, nullptr), "кодировщик звука");
        avcodec_parameters_from_context(t.stream->codecpar, t.codec);
        t.stream->time_base = t.codec->time_base;
        av_dict_set(&t.stream->metadata, "language", language.c_str(), 0);
        av_dict_set(&t.stream->metadata, "title", language == "rus" ? "Дубляж" : "Original", 0);
        t.frame = av_frame_alloc();
        t.frame->nb_samples = t.codec->frame_size;
        t.frame->format = t.codec->sample_fmt;
        t.frame->sample_rate = 48000;
        av_channel_layout_copy(&t.frame->ch_layout, &t.codec->ch_layout);
        ok(av_frame_get_buffer(t.frame, 0), "память");
        sounds.push_back(t);
    }
    std::vector<AVStream *> texts;
    for (const std::string &language : subs) {
        AVStream *s = avformat_new_stream(out, nullptr);
        s->codecpar->codec_type = AVMEDIA_TYPE_SUBTITLE;
        s->codecpar->codec_id = AV_CODEC_ID_SUBRIP;
        s->time_base = {1, 1000};
        av_dict_set(&s->metadata, "language", language.c_str(), 0);
        texts.push_back(s);
    }

    AVDictionary *options = nullptr;
    if (front) // оглавление — в начале файла
        av_dict_set(&options, "movflags", "faststart", 0);
    ok(avio_open(&out->pb, path.c_str(), AVIO_FLAG_WRITE), "файл");
    ok(avformat_write_header(out, &options), "заголовок");

    video.frame = av_frame_alloc();
    video.frame->width = width;
    video.frame->height = height;
    video.frame->format = AV_PIX_FMT_YUV420P;
    ok(av_frame_get_buffer(video.frame, 0), "память");
    AVFrame *nv12 = nullptr;
    if (video.codec && video.codec->pix_fmt == AV_PIX_FMT_NV12) {
        nv12 = av_frame_alloc();
        nv12->width = width;
        nv12->height = height;
        nv12->format = AV_PIX_FMT_NV12;
        ok(av_frame_get_buffer(nv12, 0), "память");
    }

    unsigned seed = 1;
    for (int64_t n = 0; n < int64_t(seconds) * kFps; ++n) {
        if (video.codec) {
            av_frame_make_writable(video.frame);
            if (!raw)
                paint(video.frame, n, noise, seed);
            else if (!readFrame(video.frame))
                break;
            AVFrame *f = video.frame;
            if (nv12) {
                av_frame_make_writable(nv12);
                for (int y = 0; y < height; ++y)
                    std::memcpy(nv12->data[0] + y * nv12->linesize[0], f->data[0] + y * f->linesize[0], size_t(width));
                for (int y = 0; y < height / 2; ++y)
                    for (int x = 0; x < width / 2; ++x) {
                        nv12->data[1][y * nv12->linesize[1] + 2 * x] = f->data[1][y * f->linesize[1] + x];
                        nv12->data[1][y * nv12->linesize[1] + 2 * x + 1] = f->data[2][y * f->linesize[2] + x];
                    }
                f = nv12;
            }
            f->pts = n;
            drain(out, video, f);
        }
        for (size_t k = 0; k < sounds.size(); ++k) {
            Track &t = sounds[k];
            while (t.next < (n + 1) * 48000 / kFps) {
                av_frame_make_writable(t.frame);
                for (int c = 0; c < 2; ++c)
                    for (int i = 0; i < t.frame->nb_samples; ++i) // у каждой дорожки свой тон
                        reinterpret_cast<float *>(t.frame->data[c])[i] = 0.05f * float(std::sin(double(t.next + i) * (k ? 660 : 330) * 2 * 3.14159265 / 48000));
                t.frame->pts = t.next;
                t.next += t.frame->nb_samples;
                drain(out, t, t.frame);
            }
        }
        if (n % (kFps * 4) == 0) // каждые четыре секунды — новая реплика на две секунды
            for (size_t k = 0; k < texts.size(); ++k) {
                const std::string text = "Строка " + std::to_string(n / kFps);
                AVPacket *p = av_packet_alloc();
                av_new_packet(p, int(text.size()));
                std::memcpy(p->data, text.data(), text.size());
                p->pts = p->dts = n * 1000 / kFps;
                p->duration = 2000;
                p->stream_index = texts[k]->index;
                av_packet_rescale_ts(p, {1, 1000}, texts[k]->time_base);
                ok(av_interleaved_write_frame(out, p), "субтитры");
                av_packet_free(&p);
            }
    }
    if (video.codec)
        drain(out, video, nullptr);
    for (Track &t : sounds)
        drain(out, t, nullptr);
    ok(av_write_trailer(out), "оглавление");
    avio_closep(&out->pb);
    avformat_free_context(out);
    return 0;
}
