#ifndef MY_ROBOT_AUDIO_CODEC_H
#define MY_ROBOT_AUDIO_CODEC_H

#include "codecs/no_audio_codec.h"

#include <mutex>
#include <vector>

/*
 * 带"软件参考通道"的 duplex codec，用于 AEC（回声消除）。
 *
 * 硬件没有回采引脚，所以：
 *   Write()：播放同时把 PCM 存进环形缓冲
 *   Read() ：麦克风数据 + 环形缓冲里的参考数据，交错成 MR 两通道
 *
 * AFE 看到 input_reference() == true 才会初始化 AEC。
 */
class MyRobotAudioCodec : public NoAudioCodecDuplex {
public:
    MyRobotAudioCodec(int input_sample_rate, int output_sample_rate,
                      gpio_num_t bclk, gpio_num_t ws, gpio_num_t dout, gpio_num_t din);

protected:
    int Read(int16_t* dest, int samples) override;
    int Write(const int16_t* data, int samples) override;

private:
    std::mutex ref_mutex_;
    std::vector<int16_t> ref_buffer_;
    size_t read_pos_ = 0;
    size_t write_pos_ = 0;
};

#endif // MY_ROBOT_AUDIO_CODEC_H
