#include "waveform_generator.h"

namespace
{
    // 固定测试序列：含 0、典型正负值以及 int16 上下界（32767 / -32768），便于逐字节核对
    inline constexpr std::int16_t kFixedSamples[] = {
        137, -42, 2048, -32768, 32767, 0, 900, -1200, 7, -300, 15000, -15000
    };
    inline constexpr std::uint64_t kFixedSampleCount =
        sizeof(kFixedSamples) / sizeof(kFixedSamples[0]);
}

// 保存生成配置。
WaveformGenerator::WaveformGenerator(Config config)
    : config_(config)
{
}

// 按全局采样索引生成交织样本：外循环样本、内循环通道，输出顺序与波形帧样本区一致。
void WaveformGenerator::generate(std::uint64_t firstSampleIndex, std::uint32_t samplesPerChannel,
    std::vector<std::int16_t>& out) const
{
    // 1) 清空并一次性预留 channelCount × samplesPerChannel 容量，循环内不再扩容
    out.clear();
    out.reserve(samplesPerChannel * config_.channelCount);

    // 2) 样本优先于通道：同一时刻的各通道样本连续排列，对应线上交织布局 [ch0[t0], ch1[t0], ...]
    for (std::uint32_t i = 0; i < samplesPerChannel; i++)
    {
        for (std::uint32_t ch = 0; ch < config_.channelCount; ch++)
        {
            // 固定序列阶段不做 mV→μV 换算，valueAt 直接返回原始 int16 值
            out.push_back(static_cast<std::int16_t>(valueAt(firstSampleIndex + i, ch)));
        }
    }
}

// 返回配置的通道数。
std::uint8_t WaveformGenerator::channelCount() const
{
    return config_.channelCount;
}

// 从固定测试序列取模取回样本值：索引与通道一起参与取模，通道间相位错开。
double WaveformGenerator::valueAt(std::uint64_t sampleIndex, std::uint8_t channel) const
{
    const auto pos =
        (sampleIndex * config_.channelCount + channel) % kFixedSampleCount;
    return kFixedSamples[pos];
}