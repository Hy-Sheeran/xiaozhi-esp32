#include "my_robot_audio_codec.h"

#include <driver/i2s_common.h>
#include <esp_log.h>
#include <cstring>

#define TAG "MyRobotCodec"

MyRobotAudioCodec::MyRobotAudioCodec(int input_sample_rate, int output_sample_rate,
                                     gpio_num_t bclk, gpio_num_t ws, gpio_num_t dout,
                                     gpio_num_t din)
    : NoAudioCodecDuplex(input_sample_rate, output_sample_rate, bclk, ws, dout, din) {
    /* 告诉 AFE：输入是 M + R 两通道，可以启用 AEC */
    input_reference_ = true;
    input_channels_ = 2;

    /* 约 40ms 的参考缓存（24kHz 下 960 点） */
    ref_buffer_.resize(960 * 2);

    ESP_LOGI(TAG, "AEC reference enabled, buffer=%d samples", (int)ref_buffer_.size());
}

int MyRobotAudioCodec::Read(int16_t* dest, int samples) {
    const int channels = input_channels_;   /* 2 = M + R */
    const int frames = samples / channels;

    std::vector<int32_t> mic32(frames);
    size_t bytes_read = 0;
    esp_err_t err = i2s_channel_read(rx_handle_, mic32.data(), frames * sizeof(int32_t),
                                     &bytes_read, pdMS_TO_TICKS(200));
    if (err != ESP_OK) {
        return 0;
    }
    const int got = (int)(bytes_read / sizeof(int32_t));

    std::lock_guard<std::mutex> lock(ref_mutex_);
    int j = 0;
    for (int i = 0; i < frames; i++) {
        /* 24bit 左对齐在 32bit 里，右移 12 位得到 int16 */
        int16_t mic = (i < got) ? (int16_t)(mic32[i] >> 12) : 0;

        int16_t ref = 0;
        if (read_pos_ < write_pos_) {
            ref = ref_buffer_[read_pos_++];
        }

        dest[j++] = mic;
        dest[j++] = ref;
    }

    if (read_pos_ == write_pos_) {
        read_pos_ = write_pos_ = 0;
    }

    return frames * channels;
}

int MyRobotAudioCodec::Write(const int16_t* data, int samples) {
    /* 基类负责数字音量 + 写入 I2S */
    int ret = NoAudioCodec::Write(data, samples);

    std::lock_guard<std::mutex> lock(ref_mutex_);
    if (write_pos_ - read_pos_ + samples > ref_buffer_.size()) {
        /* 溢出：丢掉最旧的数据 */
        read_pos_ = write_pos_ + samples - ref_buffer_.size();
    }
    if (read_pos_) {
        if (write_pos_ != read_pos_) {
            memmove(ref_buffer_.data(), ref_buffer_.data() + read_pos_,
                    (write_pos_ - read_pos_) * sizeof(int16_t));
        }
        write_pos_ -= read_pos_;
        read_pos_ = 0;
    }
    memcpy(&ref_buffer_[write_pos_], data, samples * sizeof(int16_t));
    write_pos_ += samples;

    return ret;
}
