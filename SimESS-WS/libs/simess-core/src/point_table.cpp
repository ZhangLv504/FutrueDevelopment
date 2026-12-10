#include "simess/core/point_table.h"

#include <algorithm>
#include <cerrno>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <unordered_map>
#include <unordered_set>

namespace simess::core
{
    namespace
    {
        struct CsvRow
        {
            int line = 0;
            std::vector<std::string> fields;
        };

        struct CsvTable
        {
            std::vector<std::string> header;
            std::vector<CsvRow> rows;
        };

        struct HeaderIndex
        {
            std::unordered_map<std::string, std::size_t> map;
        };

        const std::vector<std::string> kDeviceColumns = {
            "device_id", "name", "protocol", "endpoint", "unit_id", "baud", "parity",
            "data_bits", "stop_bits", "poll_ms", "timeout_ms", "retries", "enabled", "sbo_mode", "desc"};

        const std::vector<std::string> kPointColumns = {
            "point_id", "device_id", "name", "fc", "address", "data_type", "byte_order", "bit_index",
            "scale", "offset", "unit", "poll_ms", "deadband", "archive_s", "alarm_level",
            "limit_lolo", "limit_lo", "limit_hi", "limit_hihi", "writable", "desc"};

        std::string_view trimView(std::string_view s)
        {
            const auto isSpace = [](char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; };
            while (!s.empty() && isSpace(s.front())) s.remove_prefix(1);
            while (!s.empty() && isSpace(s.back())) s.remove_suffix(1);
            return s;
        }

        bool parseInt(std::string_view s, long long& out)
        {
            const std::string_view t = trimView(s);
            if (t.empty()) return false;
            const char* end = t.data() + t.size();
            const auto res = std::from_chars(t.data(), end, out, 10);
            return res.ec == std::errc() && res.ptr == end;
        }

        bool parseDouble(std::string_view s, double& out)
        {
            const std::string t(trimView(s));
            if (t.empty()) return false;
            char* end = nullptr;
            errno = 0;
            out = std::strtod(t.c_str(), &end);
            // 拒绝 "inf"/"nan"：点表里出现这类值一定是录入错误
            return end == t.c_str() + t.size() && errno == 0 && std::isfinite(out);
        }

        bool parseFlag(std::string_view s, bool& out)
        {
            long long v = 0;
            if (!parseInt(s, v) || (v != 0 && v != 1)) return false;
            out = v == 1;
            return true;
        }

        // 支持双引号包裹与 "" 转义；引号未闭合时 ok 置 false
        std::vector<std::string> splitFields(std::string_view line, bool& ok)
        {
            std::vector<std::string> fields;
            std::string current;
            bool inQuotes = false;
            for (std::size_t i = 0; i < line.size(); ++i)
            {
                const char c = line[i];
                if (inQuotes)
                {
                    if (c != '"')
                    {
                        current.push_back(c);
                    }
                    else if (i + 1 < line.size() && line[i + 1] == '"')
                    {
                        current.push_back('"');
                        ++i;
                    }
                    else
                    {
                        inQuotes = false;
                    }
                }
                else if (c == '"')
                {
                    inQuotes = true;
                }
                else if (c == ',')
                {
                    fields.push_back(current);
                    current.clear();
                }
                else
                {
                    current.push_back(c);
                }
            }
            fields.push_back(current);
            ok = !inQuotes;
            return fields;
        }

        bool parseCsv(std::string_view text, const std::string& file, CsvTable& table, std::vector<LoadError>& errors)
        {
            int lineNo = 0;
            std::size_t pos = 0;
            bool headerSeen = false;

            while (pos <= text.size())
            {
                const std::size_t nl = text.find('\n', pos);
                std::string_view line = text.substr(pos, nl == std::string_view::npos ? std::string_view::npos : nl - pos);
                pos = (nl == std::string_view::npos) ? text.size() + 1 : nl + 1;
                ++lineNo;

                if (lineNo == 1 && line.size() >= 3 && line.substr(0, 3) == "\xEF\xBB\xBF") line.remove_prefix(3);
                if (trimView(line).empty()) continue;

                bool ok = true;
                std::vector<std::string> fields = splitFields(line, ok);
                if (!ok)
                {
                    errors.push_back({file, lineNo, "", "引号未闭合"});
                    continue;
                }
                for (auto& f : fields) f = std::string(trimView(f));

                if (!headerSeen)
                {
                    table.header = std::move(fields);
                    headerSeen = true;
                }
                else
                {
                    table.rows.push_back({lineNo, std::move(fields)});
                }
            }

            if (!headerSeen) errors.push_back({file, 0, "", "缺少表头"});
            return headerSeen;
        }

        bool buildHeaderIndex(const CsvTable& table, const std::string& file, const std::vector<std::string>& required,
                              HeaderIndex& out, std::vector<LoadError>& errors)
        {
            bool ok = true;
            for (std::size_t i = 0; i < table.header.size(); ++i)
            {
                const std::string& name = table.header[i];
                if (!out.map.emplace(name, i).second)
                {
                    errors.push_back({file, 1, name, "列重复"});
                    ok = false;
                }
                if (std::find(required.begin(), required.end(), name) == required.end())
                {
                    // 多余列一律报错：列名拼错时静默忽略会让点表看起来"没报错"却少一列
                    errors.push_back({file, 1, name, "未知列"});
                    ok = false;
                }
            }
            for (const auto& name : required)
            {
                if (out.map.find(name) == out.map.end())
                {
                    errors.push_back({file, 1, name, "缺少列"});
                    ok = false;
                }
            }
            return ok;
        }

        const std::string& cell(const CsvRow& row, const HeaderIndex& idx, const std::string& column)
        {
            static const std::string kEmpty;
            const auto it = idx.map.find(column);
            if (it == idx.map.end() || it->second >= row.fields.size()) return kEmpty;
            return row.fields[it->second];
        }

        void addError(std::vector<LoadError>& errors, const std::string& file, int line, const std::string& column,
                      std::string message)
        {
            errors.push_back({file, line, column, std::move(message)});
        }

        bool isDeviceIdChar(char c)
        {
            return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
        }

        bool parseProtocol(const std::string& s, Protocol& out)
        {
            if (s == "modbus_tcp") { out = Protocol::ModbusTcp; return true; }
            if (s == "modbus_rtu") { out = Protocol::ModbusRtu; return true; }
            return false;
        }

        bool parseDataType(const std::string& s, DataType& out)
        {
            static const std::unordered_map<std::string, DataType> table = {
                {"BOOL", DataType::Bool},     {"BIT", DataType::Bit},         {"INT16", DataType::Int16},
                {"UINT16", DataType::UInt16}, {"INT32", DataType::Int32},     {"UINT32", DataType::UInt32},
                {"FLOAT32", DataType::Float32}, {"FLOAT64", DataType::Float64}};
            const auto it = table.find(s);
            if (it == table.end()) return false;
            out = it->second;
            return true;
        }

        bool parseByteOrder(const std::string& s, ByteOrder& out)
        {
            static const std::unordered_map<std::string, ByteOrder> table = {{"ABCD", ByteOrder::Abcd},
                                                                            {"CDAB", ByteOrder::Cdab},
                                                                            {"BADC", ByteOrder::Badc},
                                                                            {"DCBA", ByteOrder::Dcba}};
            const auto it = table.find(s);
            if (it == table.end()) return false;
            out = it->second;
            return true;
        }

        bool isWriteFunctionCode(long long fc)
        {
            return fc == 5 || fc == 6 || fc == 15 || fc == 16;
        }

        bool typeMatchesFunctionCode(DataType type, long long fc)
        {
            switch (type)
            {
            case DataType::Bool:
                return fc == 1 || fc == 2 || fc == 5 || fc == 15;
            case DataType::Bit:
                return fc == 3 || fc == 4;
            default:
                return fc == 3 || fc == 4 || fc == 6 || fc == 16;
            }
        }

        void parseDevices(const CsvTable& table, const HeaderIndex& idx, const std::string& file, PointTable& out,
                          std::vector<LoadError>& errors)
        {
            std::unordered_set<std::string> seen;
            for (const CsvRow& row : table.rows)
            {
                if (row.fields.size() != table.header.size())
                {
                    addError(errors, file, row.line, "", "字段数与表头不符（期望 " + std::to_string(table.header.size()) +
                                                             "，实际 " + std::to_string(row.fields.size()) + "）");
                    continue;
                }

                DeviceConfig dev;
                const std::string& deviceId = cell(row, idx, "device_id");
                if (deviceId.empty())
                {
                    addError(errors, file, row.line, "device_id", "必填字段为空");
                }
                else
                {
                    const bool validChars = deviceId.size() <= 16 &&
                                            std::all_of(deviceId.begin(), deviceId.end(), isDeviceIdChar);
                    if (!validChars) addError(errors, file, row.line, "device_id", "只能由 A-Z、0-9、下划线组成且不超过 16 字符");
                    if (!seen.insert(deviceId).second) addError(errors, file, row.line, "device_id", "设备号重复");
                    dev.deviceId = deviceId;
                }

                dev.name = cell(row, idx, "name");
                if (dev.name.empty()) addError(errors, file, row.line, "name", "必填字段为空");

                const std::string& protocol = cell(row, idx, "protocol");
                if (!parseProtocol(protocol, dev.protocol))
                    addError(errors, file, row.line, "protocol", "只能填 modbus_tcp 或 modbus_rtu");

                dev.endpoint = cell(row, idx, "endpoint");
                if (dev.endpoint.empty()) addError(errors, file, row.line, "endpoint", "必填字段为空");

                long long unitId = 0;
                if (!parseInt(cell(row, idx, "unit_id"), unitId) || unitId < 1 || unitId > 247)
                    addError(errors, file, row.line, "unit_id", "从站地址必须在 1～247（0 仅用于广播写）");
                else
                    dev.unitId = static_cast<std::uint8_t>(unitId);

                // 串口参数只对 RTU 有意义，TCP 行填了说明点表串行
                const bool isRtu = dev.protocol == Protocol::ModbusRtu;
                const std::string& baud = cell(row, idx, "baud");
                const std::string& parity = cell(row, idx, "parity");
                const std::string& dataBits = cell(row, idx, "data_bits");
                const std::string& stopBits = cell(row, idx, "stop_bits");
                const bool anySerialField = !baud.empty() || !parity.empty() || !dataBits.empty() || !stopBits.empty();

                if (isRtu)
                {
                    long long v = 0;
                    if (!parseInt(baud, v) || v <= 0) addError(errors, file, row.line, "baud", "RTU 设备必须填波特率");
                    else dev.baud = static_cast<int>(v);

                    if (parity.size() != 1 || (parity[0] != 'N' && parity[0] != 'E' && parity[0] != 'O'))
                        addError(errors, file, row.line, "parity", "校验位只能填 N、E 或 O");
                    else dev.parity = parity[0];

                    if (!parseInt(dataBits, v) || (v != 7 && v != 8)) addError(errors, file, row.line, "data_bits", "数据位只能填 7 或 8");
                    else dev.dataBits = static_cast<int>(v);

                    if (!parseInt(stopBits, v) || (v != 1 && v != 2)) addError(errors, file, row.line, "stop_bits", "停止位只能填 1 或 2");
                    else dev.stopBits = static_cast<int>(v);
                }
                else if (anySerialField)
                {
                    addError(errors, file, row.line, "baud", "TCP 设备不应填写串口参数");
                }

                long long pollMs = 0;
                if (!parseInt(cell(row, idx, "poll_ms"), pollMs) || pollMs <= 0)
                    addError(errors, file, row.line, "poll_ms", "轮询周期必须大于 0");
                else dev.pollMs = static_cast<int>(pollMs);

                long long timeoutMs = 0;
                if (!parseInt(cell(row, idx, "timeout_ms"), timeoutMs) || timeoutMs <= 0)
                    addError(errors, file, row.line, "timeout_ms", "超时必须大于 0");
                else dev.timeoutMs = static_cast<int>(timeoutMs);

                long long retries = 0;
                if (!parseInt(cell(row, idx, "retries"), retries) || retries < 0)
                    addError(errors, file, row.line, "retries", "重试次数不能为负");
                else dev.retries = static_cast<int>(retries);

                if (!parseFlag(cell(row, idx, "enabled"), dev.enabled))
                    addError(errors, file, row.line, "enabled", "只能填 0 或 1");

                long long sboMode = 0;
                if (!parseInt(cell(row, idx, "sbo_mode"), sboMode) || (sboMode != 0 && sboMode != 1))
                    addError(errors, file, row.line, "sbo_mode", "只能填 0（写后回读）或 1（预置—执行）");
                else dev.sboMode = static_cast<int>(sboMode);

                dev.desc = cell(row, idx, "desc");
                out.devices.push_back(std::move(dev));
            }
        }

        void parsePoints(const CsvTable& table, const HeaderIndex& idx, const std::string& file, PointTable& out,
                         std::unordered_set<std::string>& seenPointIds, std::vector<LoadError>& errors)
        {
            for (const CsvRow& row : table.rows)
            {
                if (row.fields.size() != table.header.size())
                {
                    addError(errors, file, row.line, "", "字段数与表头不符（期望 " + std::to_string(table.header.size()) +
                                                             "，实际 " + std::to_string(row.fields.size()) + "）");
                    continue;
                }

                PointDef pt;
                const std::string& pointId = cell(row, idx, "point_id");
                const std::string& deviceId = cell(row, idx, "device_id");

                if (pointId.empty())
                {
                    addError(errors, file, row.line, "point_id", "必填字段为空");
                }
                else
                {
                    if (!seenPointIds.insert(pointId).second) addError(errors, file, row.line, "point_id", "点号重复");
                    if (deviceId.empty() || pointId.rfind(deviceId + ".", 0) != 0)
                        addError(errors, file, row.line, "point_id", "点号必须以 device_id 加点号开头");
                    pt.pointId = pointId;
                }

                if (deviceId.empty()) addError(errors, file, row.line, "device_id", "必填字段为空");
                pt.deviceId = deviceId;

                pt.name = cell(row, idx, "name");
                if (pt.name.empty()) addError(errors, file, row.line, "name", "必填字段为空");

                long long fc = 0;
                if (!parseInt(cell(row, idx, "fc"), fc) || !(fc == 1 || fc == 2 || fc == 3 || fc == 4 || isWriteFunctionCode(fc)))
                    addError(errors, file, row.line, "fc", "功能码只能填 1、2、3、4、5、6、15、16（十进制）");
                else
                    pt.fc = static_cast<std::uint8_t>(fc);

                const std::string& dataType = cell(row, idx, "data_type");
                if (!parseDataType(dataType, pt.dataType))
                    addError(errors, file, row.line, "data_type", "未知数据类型");
                else if (fc != 0 && !typeMatchesFunctionCode(pt.dataType, fc))
                    addError(errors, file, row.line, "fc", "数据类型 " + dataType + " 与该功能码不匹配");

                long long address = 0;
                if (!parseInt(cell(row, idx, "address"), address) || address < 0 || address > 65535)
                {
                    addError(errors, file, row.line, "address", "协议地址必须在 0～65535");
                }
                else
                {
                    pt.address = static_cast<std::uint32_t>(address);
                    // 跨寄存器的类型要连同后续寄存器一起检查，否则会把越界留给采集期
                    const int regs = registerCount(pt.dataType);
                    if (regs > 0 && address + regs - 1 > 65535)
                        addError(errors, file, row.line, "address", "地址加上寄存器个数后超出 65535");
                }

                const std::string& byteOrder = cell(row, idx, "byte_order");
                const bool multiRegister = registerCount(pt.dataType) > 1;
                if (multiRegister)
                {
                    if (byteOrder.empty()) addError(errors, file, row.line, "byte_order", "32/64 位类型必须填字节序");
                    else if (!parseByteOrder(byteOrder, pt.byteOrder)) addError(errors, file, row.line, "byte_order", "只能填 ABCD、CDAB、BADC 或 DCBA");
                }
                else if (!byteOrder.empty())
                {
                    addError(errors, file, row.line, "byte_order", "该数据类型不跨寄存器，不应填字节序");
                }

                const std::string& bitIndex = cell(row, idx, "bit_index");
                if (pt.dataType == DataType::Bit)
                {
                    long long v = 0;
                    if (!parseInt(bitIndex, v) || v < 0 || v > 15) addError(errors, file, row.line, "bit_index", "BIT 类型必须填 0～15 的位索引");
                    else pt.bitIndex = static_cast<int>(v);
                }
                else if (!bitIndex.empty())
                {
                    addError(errors, file, row.line, "bit_index", "只有 BIT 类型才能填位索引");
                }

                if (!parseDouble(cell(row, idx, "scale"), pt.scale) || pt.scale == 0.0)
                    addError(errors, file, row.line, "scale", "换算系数必须是非 0 的有限值");
                if (!parseDouble(cell(row, idx, "offset"), pt.offset))
                    addError(errors, file, row.line, "offset", "换算偏移必须是有限值");

                pt.unit = cell(row, idx, "unit");

                long long pollMs = 0;
                if (!parseInt(cell(row, idx, "poll_ms"), pollMs) || (pollMs != 0 && (pollMs < 50 || pollMs > 60000)))
                    addError(errors, file, row.line, "poll_ms", "只能填 0（不轮询）或 50～60000");
                else pt.pollMs = static_cast<int>(pollMs);

                if (!parseDouble(cell(row, idx, "deadband"), pt.deadband) || pt.deadband < 0.0)
                    addError(errors, file, row.line, "deadband", "死区不能为负");

                long long archiveS = 0;
                if (!parseInt(cell(row, idx, "archive_s"), archiveS) || (archiveS != 0 && archiveS < 1))
                    addError(errors, file, row.line, "archive_s", "只能填 0（不归档）或大于等于 1");
                else pt.archiveS = static_cast<int>(archiveS);

                long long alarmLevel = 0;
                if (!parseInt(cell(row, idx, "alarm_level"), alarmLevel) || alarmLevel < 0 || alarmLevel > 3)
                    addError(errors, file, row.line, "alarm_level", "只能填 0～3");
                else pt.alarmLevel = static_cast<int>(alarmLevel);

                struct LimitSlot
                {
                    const char* column;
                    std::optional<double>* target;
                };
                const LimitSlot limits[] = {{"limit_lolo", &pt.limitLolo},
                                            {"limit_lo", &pt.limitLo},
                                            {"limit_hi", &pt.limitHi},
                                            {"limit_hihi", &pt.limitHihi}};
                bool limitOrderOk = true;
                double previous = 0.0;
                bool hasPrevious = false;
                for (const LimitSlot& slot : limits)
                {
                    const std::string& text = cell(row, idx, slot.column);
                    if (text.empty()) continue;
                    double value = 0.0;
                    if (!parseDouble(text, value))
                    {
                        addError(errors, file, row.line, slot.column, "限值必须是有限数值");
                        limitOrderOk = false;
                        continue;
                    }
                    *slot.target = value;
                    if (hasPrevious && !(previous < value))
                    {
                        addError(errors, file, row.line, slot.column, "限值必须严格递增（lolo < lo < hi < hihi）");
                        limitOrderOk = false;
                    }
                    previous = value;
                    hasPrevious = true;
                }
                if (limitOrderOk && pt.alarmLevel == 0 && hasPrevious)
                    addError(errors, file, row.line, "alarm_level", "告警等级为 0 时不应配置限值");

                if (!parseFlag(cell(row, idx, "writable"), pt.writable))
                    addError(errors, file, row.line, "writable", "只能填 0 或 1");
                else if (fc != 0 && pt.writable != isWriteFunctionCode(fc))
                    addError(errors, file, row.line, "writable",
                             pt.writable ? "可写点必须使用写功能码 5、6、15 或 16" : "只读点不应使用写功能码");

                pt.desc = cell(row, idx, "desc");
                out.points.push_back(std::move(pt));
            }
        }

        void checkDeviceReferences(const PointTable& table, const std::string& file, std::vector<LoadError>& errors)
        {
            std::unordered_set<std::string> deviceIds;
            for (const DeviceConfig& dev : table.devices) deviceIds.insert(dev.deviceId);

            for (const PointDef& pt : table.points)
            {
                if (pt.deviceId.empty()) continue;
                if (deviceIds.find(pt.deviceId) == deviceIds.end())
                    addError(errors, file, 0, "device_id", "点 " + pt.pointId + " 引用了不存在的设备 " + pt.deviceId);
            }
        }
    }

    std::string LoadError::toString() const
    {
        std::string text = file;
        if (line > 0) text += ":" + std::to_string(line);
        if (!column.empty()) text += " [" + column + "]";
        text += " " + message;
        return text;
    }

    int registerCount(DataType type)
    {
        switch (type)
        {
        case DataType::Bool:   return 0;
        case DataType::Bit:    return 1;
        case DataType::Int16:
        case DataType::UInt16: return 1;
        case DataType::Int32:
        case DataType::UInt32:
        case DataType::Float32: return 2;
        case DataType::Float64: return 4;
        }
        return 0;
    }

    LoadResult loadPointTableFromStrings(std::string_view devicesCsv, std::string_view pointsCsv,
                                         std::string_view generatedCsv)
    {
        LoadResult result;
        CsvTable deviceTable;
        CsvTable pointTable;
        CsvTable generatedTable;

        if (parseCsv(devicesCsv, "devices.csv", deviceTable, result.errors))
        {
            HeaderIndex idx;
            // 表头有问题时列索引不可信，继续逐行解析只会产生误报
            if (buildHeaderIndex(deviceTable, "devices.csv", kDeviceColumns, idx, result.errors))
                parseDevices(deviceTable, idx, "devices.csv", result.table, result.errors);
        }

        std::unordered_set<std::string> seenPointIds;
        if (parseCsv(pointsCsv, "points.csv", pointTable, result.errors))
        {
            HeaderIndex idx;
            if (buildHeaderIndex(pointTable, "points.csv", kPointColumns, idx, result.errors))
                parsePoints(pointTable, idx, "points.csv", result.table, seenPointIds, result.errors);
        }

        if (!generatedCsv.empty() && parseCsv(generatedCsv, "points.generated.csv", generatedTable, result.errors))
        {
            HeaderIndex idx;
            if (buildHeaderIndex(generatedTable, "points.generated.csv", kPointColumns, idx, result.errors))
                parsePoints(generatedTable, idx, "points.generated.csv", result.table, seenPointIds, result.errors);
        }

        checkDeviceReferences(result.table, "points.csv", result.errors);
        return result;
    }

    LoadResult loadPointTableFromFiles(const std::filesystem::path& devicesPath, const std::filesystem::path& pointsPath,
                                       const std::filesystem::path& generatedPath)
    {
        LoadResult result;
        const auto readFile = [&result](const std::filesystem::path& path, std::string& out) {
            std::ifstream in(path, std::ios::binary);
            if (!in)
            {
                result.errors.push_back({path.string(), 0, "", "无法打开文件"});
                return false;
            }
            std::ostringstream buffer;
            buffer << in.rdbuf();
            out = buffer.str();
            return true;
        };

        std::string devices;
        std::string points;
        std::string generated;
        const bool devicesOk = readFile(devicesPath, devices);
        const bool pointsOk = readFile(pointsPath, points);
        const bool generatedOk = generatedPath.empty() || readFile(generatedPath, generated);
        if (!devicesOk || !pointsOk || !generatedOk) return result;

        return loadPointTableFromStrings(devices, points, generated);
    }
}
