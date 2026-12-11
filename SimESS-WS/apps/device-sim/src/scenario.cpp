#include "scenario.h"

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <sstream>

namespace simess::sim
{
    namespace
    {
        std::string trim(const std::string& text)
        {
            const auto isSpace = [](char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; };
            std::size_t begin = 0;
            std::size_t end = text.size();
            while (begin < end && isSpace(text[begin])) ++begin;
            while (end > begin && isSpace(text[end - 1])) --end;
            return text.substr(begin, end - begin);
        }

        bool parseNumber(const std::string& text, double& out)
        {
            if (text.empty()) return false;
            char* end = nullptr;
            out = std::strtod(text.c_str(), &end);
            return end == text.c_str() + text.size();
        }

        bool parseFlag(const std::string& text, bool& out)
        {
            if (text == "on") { out = true; return true; }
            if (text == "off") { out = false; return true; }
            return false;
        }

        void reportError(std::vector<std::string>& errors, int line, const std::string& message)
        {
            errors.push_back("scenario:" + std::to_string(line) + " " + message);
        }
    }

    std::vector<ScenarioEvent> parseScenario(std::string_view text, std::vector<std::string>& errors)
    {
        std::vector<ScenarioEvent> events;
        int lineNo = 0;
        std::size_t pos = 0;

        while (pos <= text.size())
        {
            const std::size_t newline = text.find('\n', pos);
            std::string line(text.substr(pos, newline == std::string_view::npos ? std::string_view::npos : newline - pos));
            pos = (newline == std::string_view::npos) ? text.size() + 1 : newline + 1;
            ++lineNo;

            const std::size_t comment = line.find('#');
            if (comment != std::string::npos) line.erase(comment);
            line = trim(line);
            if (line.empty()) continue;

            std::istringstream stream(line);
            std::vector<std::string> tokens;
            std::string token;
            while (stream >> token) tokens.push_back(token);
            if (tokens.size() < 2)
            {
                reportError(errors, lineNo, "需要 时间 动作 [参数]");
                continue;
            }

            ScenarioEvent event;
            event.line = lineNo;
            if (!parseNumber(tokens[0], event.timeSeconds) || event.timeSeconds < 0.0)
            {
                reportError(errors, lineNo, "时间必须是非负数值");
                continue;
            }

            const std::string& action = tokens[1];
            if (action == "set")
            {
                event.action = ScenarioAction::Set;
                if (tokens.size() != 4 || !parseNumber(tokens[3], event.value))
                {
                    reportError(errors, lineNo, "set 需要 点号 与 工程值");
                    continue;
                }
                event.pointId = tokens[2];
            }
            else if (action == "delay")
            {
                event.action = ScenarioAction::Delay;
                double ms = 0.0;
                if (tokens.size() != 3 || !parseNumber(tokens[2], ms) || ms < 0.0)
                {
                    reportError(errors, lineNo, "delay 需要非负毫秒数");
                    continue;
                }
                event.value = ms;
            }
            else if (action == "exception")
            {
                event.action = ScenarioAction::Exception;
                double code = 0.0;
                if (tokens.size() != 3 || !parseNumber(tokens[2], code) || code < 1.0 || code > 11.0)
                {
                    reportError(errors, lineNo, "exception 需要 1～11 的异常码");
                    continue;
                }
                event.value = code;
            }
            else if (action == "reject" || action == "silent")
            {
                event.action = action == "reject" ? ScenarioAction::Reject : ScenarioAction::Silent;
                if (tokens.size() != 3 || !parseFlag(tokens[2], event.flag))
                {
                    reportError(errors, lineNo, action + " 需要 on 或 off");
                    continue;
                }
            }
            else if (action == "drop")
            {
                event.action = ScenarioAction::Drop;
                if (tokens.size() != 2) reportError(errors, lineNo, "drop 不带参数");
            }
            else if (action == "clear")
            {
                event.action = ScenarioAction::Clear;
                if (tokens.size() != 2) reportError(errors, lineNo, "clear 不带参数");
            }
            else if (action == "stop")
            {
                event.action = ScenarioAction::Stop;
                if (tokens.size() != 2) reportError(errors, lineNo, "stop 不带参数");
            }
            else
            {
                reportError(errors, lineNo, "未知动作 " + action);
                continue;
            }

            events.push_back(std::move(event));
        }

        std::stable_sort(events.begin(), events.end(),
                         [](const ScenarioEvent& a, const ScenarioEvent& b) { return a.timeSeconds < b.timeSeconds; });
        return events;
    }

    std::vector<ScenarioEvent> loadScenarioFile(const std::filesystem::path& path, std::vector<std::string>& errors)
    {
        std::ifstream in(path, std::ios::binary);
        if (!in)
        {
            errors.push_back(path.string() + " 无法打开");
            return {};
        }
        std::ostringstream buffer;
        buffer << in.rdbuf();
        return parseScenario(buffer.str(), errors);
    }
}
