#ifndef SIMESS_WS_SCENARIO_H
#define SIMESS_WS_SCENARIO_H

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace simess::sim
{
    enum class ScenarioAction
    {
        Set,      ///< set <point_id> <工程值>
        Delay,    ///< delay <毫秒>
        Exception,///< exception <异常码>
        Reject,   ///< reject <on|off>，写命令返回成功但映像不变
        Silent,   ///< silent <on|off>，收到请求不响应
        Drop,     ///< drop，断开全部连接
        Clear,    ///< clear，清除全部注入
        Stop,     ///< stop，结束运行
    };

    struct ScenarioEvent
    {
        double timeSeconds = 0.0;
        ScenarioAction action = ScenarioAction::Clear;
        std::string pointId;
        double value = 0.0;
        bool flag = false;
        int line = 0;
    };

    /// 解析场景脚本，错误一次性收集；事件按时间稳定排序
    std::vector<ScenarioEvent> parseScenario(std::string_view text, std::vector<std::string>& errors);

    /// 读取场景文件；打不开时在 errors 中记录并返回空
    std::vector<ScenarioEvent> loadScenarioFile(const std::filesystem::path& path, std::vector<std::string>& errors);
}

#endif // SIMESS_WS_SCENARIO_H
