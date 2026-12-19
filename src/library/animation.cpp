// ORION Media Center - Pictures that move: animated GIF and WebP, decoded within a memory cap.
// Copyright (C) 2026 BlackBearReloaded
// SPDX-License-Identifier: GPL-3.0-or-later

#include "library/animation.hpp"

#include "third_party/stb/image.h"

#if defined(HUI_FFMPEG_PREVIEW_AUDIO)
#include "audio/stream_ring.hpp"
#endif

#include <algorithm>
#include <cstdint>
#include <cstring>

#if defined(HUI_FFMPEG_PREVIEWS)
#include <sys/stat.h>
extern "C"
{
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libswscale/swscale.h>
#if defined(HUI_FFMPEG_PREVIEW_AUDIO)
#include <libswresample/swresample.h>
#endif
}
#endif

// Animated WebP needs libwebp's demuxer, which the console's build links
// (PacBrew's libwebpdemux); elsewhere such a file is refused.
#if defined(__PROSPERO__)
#include <webp/demux.h>
#define HUI_WEBP_ANIMATION 1
#endif

namespace hui::library
{

namespace
{

std::uint32_t le16(std::string_view bytes, std::size_t at)
{
    return static_cast<std::uint32_t>(static_cast<std::uint8_t>(bytes[at])) |
           static_cast<std::uint32_t>(static_cast<std::uint8_t>(bytes[at + 1])) << 8;
}

std::uint32_t le24(std::string_view bytes, std::size_t at)
{
    return le16(bytes, at) | static_cast<std::uint32_t>(static_cast<std::uint8_t>(bytes[at + 2]))
                                 << 16;
}

std::uint32_t le32(std::string_view bytes, std::size_t at)
{
    return le16(bytes, at) | le16(bytes, at + 2) << 16;
}

bool is_gif(std::string_view bytes)
{
    return bytes.size() >= 13 &&
           (bytes.compare(0, 6, "GIF87a") == 0 || bytes.compare(0, 6, "GIF89a") == 0);
}

bool is_webp(std::string_view bytes)
{
    return bytes.size() >= 16 && bytes.compare(0, 4, "RIFF") == 0 &&
           bytes.compare(8, 4, "WEBP") == 0;
}

// Skips a run of GIF data sub-blocks (a length byte, that many bytes, until
// a zero length). False if the file ends first.
bool skip_sub_blocks(std::string_view bytes, std::size_t *at)
{
    while (*at < bytes.size())
    {
        const std::size_t length = static_cast<std::uint8_t>(bytes[*at]);
        *at += 1;
        if (length == 0)
            return true;
        *at += length;
    }
    return false;
}

std::size_t colour_table(unsigned flags)
{
    return (flags & 0x80) != 0 ? 3u * (2u << (flags & 7)) : 0u;
}

bool probe_gif(std::string_view bytes, AnimationInfo *out)
{
    out->width = static_cast<int>(le16(bytes, 6));
    out->height = static_cast<int>(le16(bytes, 8));
    std::size_t at = 13 + colour_table(static_cast<std::uint8_t>(bytes[10]));
    while (at < bytes.size())
    {
        const auto tag = static_cast<std::uint8_t>(bytes[at++]);
        if (tag == 0x21) // an extension: its label, then sub-blocks
        {
            ++at;
            if (!skip_sub_blocks(bytes, &at))
                break;
        }
        else if (tag == 0x2c) // a frame: where it goes, its colours, its pixels
        {
            if (at + 10 > bytes.size())
                break;
            ++out->frames;
            at += 9 + colour_table(static_cast<std::uint8_t>(bytes[at + 8]));
            ++at; // the LZW code size
            if (!skip_sub_blocks(bytes, &at))
                break;
        }
        else // 0x3b, the end; anything else is a broken file, read so far
            break;
    }
    return out->frames > 1 && out->width > 0 && out->height > 0;
}

bool probe_webp(std::string_view bytes, AnimationInfo *out)
{
    bool animated = false;
    std::size_t at = 12;
    while (at + 8 <= bytes.size())
    {
        const std::string_view kind = bytes.substr(at, 4);
        const std::size_t size = le32(bytes, at + 4);
        const std::size_t payload = at + 8;
        if (kind == "VP8X" && payload + 10 <= bytes.size())
        {
            animated = (static_cast<std::uint8_t>(bytes[payload]) & 0x02) != 0;
            out->width = static_cast<int>(le24(bytes, payload + 4) + 1);
            out->height = static_cast<int>(le24(bytes, payload + 7) + 1);
        }
        else if (kind == "ANMF")
            ++out->frames;
        at = payload + size + (size & 1);
        if (at < payload) // a size that wraps around: a broken file
            break;
    }
    // Even one frame: libwebp's plain decoder refuses an animated file.
    return animated && out->frames > 0;
}

} // namespace

bool probe_animation(std::string_view bytes, AnimationInfo *out)
{
    *out = AnimationInfo();
    bool moving = false;
    if (is_gif(bytes))
        moving = probe_gif(bytes, out);
    else if (is_webp(bytes))
        moving = probe_webp(bytes, out);
    if (!moving)
        *out = AnimationInfo();
    return moving;
}

AnimationRefusal plan_animation(const AnimationInfo &info, AnimationPlan *plan)
{
    *plan = AnimationPlan();
    if (info.width < 1 || info.height < 1 ||
        static_cast<long long>(info.width) * info.height > kAnimationCanvas)
        return AnimationRefusal::canvas;
    if (info.frames < 1 || info.frames > kAnimationFrames)
        return AnimationRefusal::length;
    for (int factor = 1;; ++factor)
    {
        const int width = info.width / factor;
        const int height = info.height / factor;
        const int longest = std::max(width, height);
        if (factor > 1 && longest < kAnimationSmallest)
            return AnimationRefusal::length;
        if (width < 1 || height < 1)
            return AnimationRefusal::length;
        const std::size_t bytes = static_cast<std::size_t>(width) *
                                  static_cast<std::size_t>(height) * 4u *
                                  static_cast<std::size_t>(info.frames);
        if (longest <= kAnimationSide && bytes <= kAnimationBytes)
        {
            plan->factor = factor;
            plan->width = width;
            plan->height = height;
            plan->bytes = bytes;
            return AnimationRefusal::none;
        }
    }
}

struct AnimationDecoder::State
{
    int factor = 1;
    hui_gif *gif = nullptr;
#if defined(HUI_WEBP_ANIMATION)
    WebPAnimDecoder *webp = nullptr;
    int webp_width = 0;
    int webp_height = 0;
    int webp_time = 0; // when the frame given last ended, in ms
#endif

    ~State()
    {
        hui_gif_close(gif);
#if defined(HUI_WEBP_ANIMATION)
        if (webp != nullptr)
            WebPAnimDecoderDelete(webp);
#endif
    }
};

AnimationDecoder::AnimationDecoder() = default;
AnimationDecoder::~AnimationDecoder() = default;

bool AnimationDecoder::open(std::string_view bytes, int factor)
{
    state_.reset();
    if (bytes.empty() || bytes.size() > kAnimationFile)
        return false;
    auto state = std::make_unique<State>();
    state->factor = std::max(factor, 1);
    if (is_gif(bytes))
        state->gif = hui_gif_open(reinterpret_cast<const unsigned char *>(bytes.data()),
                                  static_cast<int>(bytes.size()));
#if defined(HUI_WEBP_ANIMATION)
    else if (is_webp(bytes))
    {
        WebPAnimDecoderOptions options;
        if (!WebPAnimDecoderOptionsInit(&options))
            return false;
        options.color_mode = MODE_RGBA;
        options.use_threads = 0; // it already runs off the main thread
        WebPData data = {reinterpret_cast<const std::uint8_t *>(bytes.data()), bytes.size()};
        state->webp = WebPAnimDecoderNew(&data, &options);
        WebPAnimInfo info;
        if (state->webp == nullptr || !WebPAnimDecoderGetInfo(state->webp, &info))
            return false;
        state->webp_width = static_cast<int>(info.canvas_width);
        state->webp_height = static_cast<int>(info.canvas_height);
    }
    if (state->gif == nullptr && state->webp == nullptr)
        return false;
#else
    if (state->gif == nullptr)
        return false;
#endif
    state_ = std::move(state);
    return true;
}

bool AnimationDecoder::next(Image *frame, int *delay_ms)
{
    *frame = Image();
    *delay_ms = 0;
    if (!state_)
        return false;
    const std::uint8_t *pixels = nullptr;
    int width = 0;
    int height = 0;
    int delay = 0;
    if (state_->gif != nullptr)
        pixels = hui_gif_next(state_->gif, &width, &height, &delay);
#if defined(HUI_WEBP_ANIMATION)
    else if (state_->webp != nullptr && WebPAnimDecoderHasMoreFrames(state_->webp))
    {
        std::uint8_t *canvas = nullptr;
        int ends = 0;
        if (WebPAnimDecoderGetNext(state_->webp, &canvas, &ends))
        {
            pixels = canvas;
            width = state_->webp_width;
            height = state_->webp_height;
            delay = ends - state_->webp_time;
            state_->webp_time = ends;
        }
    }
#endif
    if (pixels == nullptr)
        return false;
    shrink_rgba(pixels, width, height, state_->factor, frame);
    *delay_ms = delay <= 10 ? 100 : delay;
    return !frame->rgba.empty();
}

struct VideoPreviewDecoder::State
{
#if defined(HUI_FFMPEG_PREVIEWS)
    AVFormatContext *format = nullptr;
    AVCodecContext *codec = nullptr;
    AVPacket *packet = nullptr;
    AVFrame *decoded = nullptr;
    SwsContext *scale = nullptr;
    int stream = -1;
    int delay = 100;
    int output_side = 320;
    int canvas_pixels = kAnimationCanvas;
    float duration = 0.0f;
    bool draining = false;
    std::int64_t start_ms = AV_NOPTS_VALUE;
    std::int64_t next_ms = 0;
    const std::atomic<bool> *cancel = nullptr;

#if defined(HUI_FFMPEG_PREVIEW_AUDIO)
    int audio_stream = -1;
    AVCodecContext *audio_codec = nullptr;
    AVFrame *audio_frame = nullptr;
    SwrContext *resampler = nullptr;
    audio::StreamRing *audio_ring = nullptr;
    std::vector<float> audio_samples;
    float seek_seconds = 0.0f;

    void open_audio(audio::StreamRing *ring, float start)
    {
        if (ring == nullptr)
            return;
        const AVCodec *decoder = nullptr;
        const int index = av_find_best_stream(format, AVMEDIA_TYPE_AUDIO, -1, stream, &decoder, 0);
        if (index < 0 || decoder == nullptr)
            return;
        const auto *params = format->streams[index]->codecpar;
        if (params->sample_rate < 8000 || params->sample_rate > 192000 ||
            params->ch_layout.nb_channels < 1 || params->ch_layout.nb_channels > 8)
            return;
        audio_codec = avcodec_alloc_context3(decoder);
        audio_frame = av_frame_alloc();
        if (audio_codec == nullptr || audio_frame == nullptr ||
            avcodec_parameters_to_context(audio_codec, params) < 0)
            return;
        audio_codec->thread_count = 1;
        if (avcodec_open2(audio_codec, decoder, nullptr) < 0)
            return;
        AVChannelLayout stereo = AV_CHANNEL_LAYOUT_STEREO;
        if (swr_alloc_set_opts2(&resampler, &stereo, AV_SAMPLE_FMT_FLT, 48000,
                                &audio_codec->ch_layout, audio_codec->sample_fmt,
                                audio_codec->sample_rate, 0, nullptr) < 0 ||
            swr_init(resampler) < 0)
            return;
        audio_stream = index;
        audio_ring = ring;
        seek_seconds = start;
    }

    void decode_audio()
    {
        if (avcodec_send_packet(audio_codec, packet) < 0)
            return;
        while (!cancel->load() && avcodec_receive_frame(audio_codec, audio_frame) == 0)
        {
            const int capacity = swr_get_out_samples(resampler, audio_frame->nb_samples);
            if (capacity <= 0 || capacity > 32768)
                continue;
            audio_samples.resize(static_cast<std::size_t>(capacity) * 2);
            auto *out = reinterpret_cast<std::uint8_t *>(audio_samples.data());
            const int samples =
                swr_convert(resampler, &out, capacity,
                            const_cast<const std::uint8_t **>(audio_frame->extended_data),
                            audio_frame->nb_samples);
            if (samples <= 0)
                continue;
            int skip = 0;
            if (seek_seconds > 0.0f && audio_frame->best_effort_timestamp != AV_NOPTS_VALUE)
            {
                const auto pts = av_rescale_q(audio_frame->best_effort_timestamp,
                                              format->streams[audio_stream]->time_base, {1, 1000});
                const double seconds =
                    (static_cast<double>(pts) - (start_ms == AV_NOPTS_VALUE ? 0.0 : start_ms)) /
                    1000.0;
                skip = static_cast<int>(std::clamp((seek_seconds - seconds) * 48000.0, 0.0,
                                                   static_cast<double>(samples)));
            }
            audio_ring->write(audio_samples.data() + skip * 2, samples - skip);
        }
    }
#endif

    ~State()
    {
#if defined(HUI_FFMPEG_PREVIEW_AUDIO)
        swr_free(&resampler);
        av_frame_free(&audio_frame);
        avcodec_free_context(&audio_codec);
#endif
        sws_freeContext(scale);
        av_frame_free(&decoded);
        av_packet_free(&packet);
        avcodec_free_context(&codec);
        avformat_close_input(&format);
    }

    bool receive()
    {
        while (!cancel->load())
        {
            const int status = avcodec_receive_frame(codec, decoded);
            if (status == 0)
                return true;
            if (status != AVERROR(EAGAIN) || draining)
                return false;
            while (!cancel->load())
            {
                const int read = av_read_frame(format, packet);
                if (read < 0)
                {
                    draining = true;
                    if (read != AVERROR_EOF || avcodec_send_packet(codec, nullptr) < 0)
                        return false;
                    break;
                }
#if defined(HUI_FFMPEG_PREVIEW_AUDIO)
                if (packet->stream_index == audio_stream)
                    decode_audio();
#endif
                const bool video = packet->stream_index == stream;
                const int sent = video ? avcodec_send_packet(codec, packet) : 0;
                av_packet_unref(packet);
                if (sent < 0)
                    return false;
                if (video)
                    break;
            }
        }
        return false;
    }
#endif
};

VideoPreviewDecoder::VideoPreviewDecoder() = default;
VideoPreviewDecoder::~VideoPreviewDecoder() = default;

bool VideoPreviewDecoder::open(const std::string &path, const std::atomic<bool> &cancel,
                               float start, audio::StreamRing *audio, bool presentation)
{
    (void)audio;
    (void)presentation;
    state_.reset();
#if defined(HUI_FFMPEG_PREVIEWS)
    struct stat file
    {
    };
    constexpr std::int64_t max_file = 2LL << 30;
    if (!path.starts_with('/') || (!path.ends_with(".mp4") && !path.ends_with(".MP4")) ||
        ::stat(path.c_str(), &file) != 0 || !S_ISREG(file.st_mode) || file.st_size <= 0 ||
        file.st_size > max_file || cancel.load())
        return false;
    auto state = std::make_unique<State>();
    state->cancel = &cancel;
    if (presentation)
    {
        state->output_side = 3840;
        state->canvas_pixels = 3840 * 2160;
    }
    state->format = avformat_alloc_context();
    if (state->format == nullptr)
        return false;
    state->format->interrupt_callback = {
        [](void *flag) -> int { return static_cast<State *>(flag)->cancel->load(); }, state.get()};
    // Constrain the demuxer to local MP4 and disallow external media references.
    AVDictionary *options = nullptr;
    av_dict_set(&options, "protocol_whitelist", "file", 0);
    av_dict_set(&options, "enable_drefs", "0", 0);
    const auto *mov = av_find_input_format("mov");
    const int opened =
        mov == nullptr ? -1 : avformat_open_input(&state->format, path.c_str(), mov, &options);
    av_dict_free(&options);
    if (opened < 0)
        return false;
    const AVCodec *decoder = nullptr;
    state->stream = av_find_best_stream(state->format, AVMEDIA_TYPE_VIDEO, -1, -1, &decoder, 0);
    if (state->stream < 0 || decoder == nullptr)
        return false;
    auto *stream = state->format->streams[state->stream];
    const auto *params = stream->codecpar;
    if ((params->codec_id != AV_CODEC_ID_H264 && params->codec_id != AV_CODEC_ID_HEVC &&
         params->codec_id != AV_CODEC_ID_MPEG4) ||
        params->width <= 0 || params->height <= 0 ||
        static_cast<long long>(params->width) * params->height > state->canvas_pixels)
        return false;
    state->codec = avcodec_alloc_context3(decoder);
    state->packet = av_packet_alloc();
    state->decoded = av_frame_alloc();
    if (state->codec == nullptr || state->packet == nullptr || state->decoded == nullptr ||
        avcodec_parameters_to_context(state->codec, params) < 0)
        return false;
    state->codec->thread_count = presentation ? 3 : 1;
    // FFmpeg checks internally padded coded dimensions here. The visible frame
    // remains subject to kAnimationCanvas both before and after decoding.
    state->codec->max_pixels = presentation ? 4096 * 2304 : 2176 * 1280;
    if (avcodec_open2(state->codec, decoder, nullptr) < 0)
        return false;
    const AVRational rate = av_guess_frame_rate(state->format, stream, nullptr);
    if (rate.num > 0 && rate.den > 0)
        state->delay = static_cast<int>(
            std::clamp(av_rescale(rate.den, 1000, rate.num), std::int64_t{presentation ? 16 : 100}, std::int64_t{500}));
    if (stream->duration > 0)
        state->duration = static_cast<float>(stream->duration * av_q2d(stream->time_base));
    else if (state->format->duration > 0)
        state->duration = static_cast<float>(state->format->duration / double(AV_TIME_BASE));
    if (stream->start_time != AV_NOPTS_VALUE)
        state->start_ms = av_rescale_q(stream->start_time, stream->time_base, {1, 1000});
    if (start > 0.0f)
    {
        state->next_ms = static_cast<std::int64_t>(start * 1000.0f);
        const auto offset = av_rescale_q(state->next_ms, {1, 1000}, stream->time_base);
        const auto origin = stream->start_time == AV_NOPTS_VALUE ? 0 : stream->start_time;
        if (av_seek_frame(state->format, state->stream, origin + offset, AVSEEK_FLAG_BACKWARD) < 0)
            return false;
        if (state->start_ms == AV_NOPTS_VALUE)
            state->start_ms = 0;
    }
#if defined(HUI_FFMPEG_PREVIEW_AUDIO)
    state->open_audio(audio, start);
#endif
    state_ = std::move(state);
    return true;
#else
    (void)path;
    (void)cancel;
    (void)start;
    return false;
#endif
}

float VideoPreviewDecoder::duration() const
{
#if defined(HUI_FFMPEG_PREVIEWS)
    return state_ ? state_->duration : 0.0f;
#else
    return 0.0f;
#endif
}

bool VideoPreviewDecoder::next(Image *frame, int *delay_ms, float *timestamp)
{
#if defined(HUI_FFMPEG_PREVIEWS)
    if (!state_)
        return false;
    auto &state = *state_;
    const int side = state.output_side;
    while (state.receive())
    {
        const auto *video = state.decoded;
        if (video->width <= 0 || video->height <= 0 ||
            static_cast<long long>(video->width) * video->height > state.canvas_pixels)
            return false;
        auto elapsed = state.next_ms;
        if (video->best_effort_timestamp != AV_NOPTS_VALUE)
        {
            const auto ms = av_rescale_q(video->best_effort_timestamp,
                                         state.format->streams[state.stream]->time_base, {1, 1000});
            if (state.start_ms == AV_NOPTS_VALUE)
                state.start_ms = ms;
            if (ms < state.start_ms)
                continue;
            const auto delta =
                static_cast<std::uint64_t>(ms) - static_cast<std::uint64_t>(state.start_ms);
            if (delta > static_cast<std::uint64_t>(INT32_MAX))
                return false;
            elapsed = static_cast<std::int64_t>(delta);
            if (elapsed + 12 < state.next_ms)
                continue;
        }
        const auto sar = av_guess_sample_aspect_ratio(
            state.format, state.format->streams[state.stream], state.decoded);
        const double display_width =
            video->width * (sar.num > 0 && sar.den > 0 ? av_q2d(sar) : 1.0);
        const double longest = std::max({display_width, double(video->height), double(side)});
        const int width = std::max(1, static_cast<int>(display_width * side / longest + 0.5));
        const int height = std::max(1, static_cast<int>(video->height * side / longest + 0.5));
        state.scale = sws_getCachedContext(
            state.scale, video->width, video->height, static_cast<AVPixelFormat>(video->format),
            width, height, AV_PIX_FMT_RGBA, SWS_BILINEAR, nullptr, nullptr, nullptr);
        if (state.scale == nullptr)
            return false;
        // swscale's vector stores need room beyond the last pixel of a row.
        const int stride = (width * 4 + 31) & ~31;
        frame->rgba.resize(static_cast<std::size_t>(stride) * height + 32);
        std::uint8_t *destination[] = {frame->rgba.data(), nullptr, nullptr, nullptr};
        const int strides[] = {stride, 0, 0, 0};
        if (sws_scale(state.scale, video->data, video->linesize, 0, video->height, destination,
                      strides) != height)
            return false;
        for (int row = 1; stride != width * 4 && row < height; ++row)
            std::memmove(destination[0] + row * width * 4, destination[0] + row * stride,
                         width * 4);
        frame->rgba.resize(static_cast<std::size_t>(width) * height * 4);
        frame->width = width;
        frame->height = height;
        *delay_ms = state.delay;
        state.next_ms = elapsed + state.delay;
        *timestamp = elapsed / 1000.0f;
        return true;
    }
#else
    (void)frame;
    (void)delay_ms;
    (void)timestamp;
#endif
    return false;
}

void AnimationClock::advance(float dt)
{
    if (delays.empty())
        return;
    frame = std::min(frame, delays.size() - 1);
    into += std::max(dt, 0.0f);
    // A frame skipped is better than the animation falling behind the
    // clock; never more than one lap in a frame.
    for (std::size_t step = 0; step < delays.size(); ++step)
    {
        const float lasts = static_cast<float>(delays[frame]) / 1000.0f;
        if (into < lasts)
            return;
        if (frame + 1 >= delays.size() && !complete)
        {
            into = lasts; // wait on the last frame there for the next one
            return;
        }
        into -= lasts;
        frame = (frame + 1) % delays.size();
    }
    into = 0.0f;
}

} // namespace hui::library
