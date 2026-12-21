#ifndef SIMECG_WS_WAVEFORM_GENERATOR_H
#define SIMECG_WS_WAVEFORM_GENERATOR_H

// 波形生成模块：按全局采样索引确定性生成多通道 int16 样本，作为 device-sim 的数据源。
// 生成只依赖 sampleIndex 与 Config，不依赖时钟与运行状态，相同索引恒得相同样本。

#include <cstdint>
#include <vector>

/**
 * @brief 确定性波形发生器：给定全局采样索引返回交织的多通道 int16 样本。
 *
 * 生命周期：由 SimServer 按值持有，构造后配置不变。
 * 线程模型：无内部可变状态，可在任意线程调用；调用方需保证 out 不被并发写。
 * 错误处理：不做错误返回；通道数等字段合法性由上层 encodeWaveformBody 校验。
 */
class WaveformGenerator
{
public:
    /// 波形生成配置：当前为固定测试序列阶段，仅 channelCount 生效
    struct Config
    {
        std::uint8_t channelCount = 1;      ///< 通道数，只接受 1 或 3，与帧 channelCount 字段一致
        double heartRateBpm = 60.0;         ///< 目标心率（BPM），固定序列阶段未使用
        std::uint32_t seed = 1;             ///< 随机种子，固定序列阶段未使用
    };

    /**
     * @brief 保存波形生成配置。
     * @param config 生成参数，按值拷贝
     */
    explicit WaveformGenerator(Config config);

    /**
     * @brief 按全局采样索引生成交织的多通道样本。
     * @param firstSampleIndex 本批首样本的全局索引
     * @param samplesPerChannel 单通道样本数，至少为 1
     * @param[out] out 输出缓冲；先清空再追加 channelCount × samplesPerChannel 个样本
     */
    void generate(std::uint64_t firstSampleIndex, std::uint32_t samplesPerChannel,
                  std::vector<std::int16_t>& out) const;

    /**
     * @brief 返回配置的通道数，作为波形帧 channelCount 字段的取值。
     * @return 通道数（1 或 3，构造后不变）
     */
    std::uint8_t channelCount() const;

private:
    /// 返回指定索引与通道的原始样本值（固定测试序列取模）
    double valueAt(std::uint64_t sampleIndex, std::uint8_t channel) const;

    Config config_{};   ///< 构造时保存的生成配置，之后只读
};

#endif // SIMECG_WS_WAVEFORM_GENERATOR_H