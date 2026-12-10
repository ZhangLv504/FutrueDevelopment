#include "simess/core/point_table.h"

#include <cstdio>
#include <string>

using namespace simess::core;

namespace
{
    int g_checks = 0;
    int g_failures = 0;

    void check(bool condition, const char* expression, const char* file, int line)
    {
        ++g_checks;
        if (condition) return;
        ++g_failures;
        std::printf("FAIL %s:%d  %s\n", file, line, expression);
    }

#define CHECK(condition) check((condition), #condition, __FILE__, __LINE__)

    const char* const kDeviceHeader =
        "device_id,name,protocol,endpoint,unit_id,baud,parity,data_bits,stop_bits,poll_ms,timeout_ms,retries,enabled,sbo_mode,desc";
    const char* const kDeviceRow = "PCS1,1#变流器,modbus_tcp,127.0.0.1:502,1,,,,,1000,500,2,1,0,";
    const char* const kRtuRow = "METER1,关口电表,modbus_rtu,COM3,1,9600,N,8,1,5000,800,2,1,0,";
    const char* const kPointHeader =
        "point_id,device_id,name,fc,address,data_type,byte_order,bit_index,scale,offset,unit,poll_ms,deadband,archive_s,"
        "alarm_level,limit_lolo,limit_lo,limit_hi,limit_hihi,writable,desc";
    const char* const kValidPoint = "PCS1.P_AC,PCS1,有功功率,4,100,INT16,,,0.1,0,kW,1000,0.5,60,1,,,1000,1200,0,";

    LoadResult loadPoints(const std::string& rows, const std::string& generated = {})
    {
        const std::string devices = std::string(kDeviceHeader) + "\n" + kDeviceRow + "\n";
        return loadPointTableFromStrings(devices, std::string(kPointHeader) + "\n" + rows, generated);
    }

    bool hasError(const LoadResult& result, const std::string& column, const std::string& messagePart)
    {
        for (const LoadError& error : result.errors)
        {
            if (error.column == column && error.message.find(messagePart) != std::string::npos) return true;
        }
        return false;
    }

    // 每一行只改一列，便于确认是哪个校验规则命中
    void expectPointError(const char* row, const char* column, const char* messagePart)
    {
        const LoadResult result = loadPoints(std::string(row) + "\n");
        const bool matched = !result.ok() && hasError(result, column, messagePart);
        check(matched, row, __FILE__, __LINE__);
        if (matched) return;
        std::printf("  期望 列=%s 信息含\"%s\"，实际错误：\n", column, messagePart);
        for (const LoadError& error : result.errors) std::printf("    %s\n", error.toString().c_str());
    }

    void testValidLoad()
    {
        const LoadResult result = loadPoints(std::string(kValidPoint) + "\n");
        CHECK(result.ok());
        CHECK(result.table.devices.size() == 1);
        CHECK(result.table.points.size() == 1);

        const PointDef& pt = result.table.points.front();
        CHECK(pt.pointId == "PCS1.P_AC");
        CHECK(pt.deviceId == "PCS1");
        CHECK(pt.fc == 4);
        CHECK(pt.address == 100);
        CHECK(pt.dataType == DataType::Int16);
        CHECK(pt.byteOrder == ByteOrder::None);
        CHECK(pt.bitIndex == -1);
        CHECK(pt.scale == 0.1);
        CHECK(pt.offset == 0.0);
        CHECK(pt.unit == "kW");
        CHECK(pt.pollMs == 1000);
        CHECK(pt.deadband == 0.5);
        CHECK(pt.archiveS == 60);
        CHECK(pt.alarmLevel == 1);
        CHECK(pt.limitHi.has_value() && *pt.limitHi == 1000.0);
        CHECK(pt.limitHihi.has_value() && *pt.limitHihi == 1200.0);
        CHECK(!pt.limitLolo.has_value());
        CHECK(!pt.writable);

        const DeviceConfig& dev = result.table.devices.front();
        CHECK(dev.deviceId == "PCS1");
        CHECK(dev.protocol == Protocol::ModbusTcp);
        CHECK(dev.endpoint == "127.0.0.1:502");
        CHECK(dev.unitId == 1);
        CHECK(dev.pollMs == 1000);
        CHECK(dev.timeoutMs == 500);
        CHECK(dev.retries == 2);
        CHECK(dev.enabled);
        CHECK(dev.sboMode == 0);
    }

    void testRtuDevice()
    {
        const std::string devices = std::string(kDeviceHeader) + "\n" + kRtuRow + "\n";
        const LoadResult result = loadPointTableFromStrings(devices, std::string(kPointHeader) + "\n");
        CHECK(result.ok());
        CHECK(result.table.devices.size() == 1);
        const DeviceConfig& dev = result.table.devices.front();
        CHECK(dev.protocol == Protocol::ModbusRtu);
        CHECK(dev.baud == 9600);
        CHECK(dev.parity == 'N');
        CHECK(dev.dataBits == 8);
        CHECK(dev.stopBits == 1);
    }

    void testReferenceAndIdentity()
    {
        expectPointError("PCS1.X,PCS9,测试,4,100,INT16,,,1,0,,1000,0,60,0,,,,,0,", "device_id", "不存在的设备");
        expectPointError("X1.P,PCS1,测试,4,100,INT16,,,1,0,,1000,0,60,0,,,,,0,", "point_id", "必须以 device_id");
        expectPointError(",PCS1,测试,4,100,INT16,,,1,0,,1000,0,60,0,,,,,0,", "point_id", "必填字段为空");

        const std::string duplicated = std::string(kValidPoint) + "\n" + kValidPoint + "\n";
        const LoadResult result = loadPoints(duplicated);
        CHECK(!result.ok());
        CHECK(hasError(result, "point_id", "点号重复"));
    }

    void testAddressAndType()
    {
        expectPointError("PCS1.X,PCS1,测试,4,65535,INT32,ABCD,,1,0,,1000,0,60,0,,,,,0,", "address", "超出 65535");
        expectPointError("PCS1.X,PCS1,测试,4,65536,INT16,,,1,0,,1000,0,60,0,,,,,0,", "address", "0～65535");
        expectPointError("PCS1.X,PCS1,测试,3,100,BOOL,,,1,0,,1000,0,60,0,,,,,0,", "fc", "不匹配");
        expectPointError("PCS1.X,PCS1,测试,9,100,INT16,,,1,0,,1000,0,60,0,,,,,0,", "fc", "只能填");
        expectPointError("PCS1.X,PCS1,测试,4,100,UINT24,,,1,0,,1000,0,60,0,,,,,0,", "data_type", "未知数据类型");
    }

    void testByteOrderAndBitIndex()
    {
        expectPointError("PCS1.X,PCS1,测试,4,100,INT32,,,1,0,,1000,0,60,0,,,,,0,", "byte_order", "必须填字节序");
        expectPointError("PCS1.X,PCS1,测试,4,100,INT32,ABDC,,1,0,,1000,0,60,0,,,,,0,", "byte_order", "只能填");
        expectPointError("PCS1.X,PCS1,测试,4,100,INT16,ABCD,,1,0,,1000,0,60,0,,,,,0,", "byte_order", "不应填字节序");
        expectPointError("PCS1.X,PCS1,测试,4,2100,BIT,,,1,0,,100,0,0,3,,,,,0,", "bit_index", "必须填");
        expectPointError("PCS1.X,PCS1,测试,4,2100,BIT,,16,1,0,,100,0,0,3,,,,,0,", "bit_index", "0～15");
        expectPointError("PCS1.X,PCS1,测试,4,100,INT16,,3,1,0,,1000,0,60,0,,,,,0,", "bit_index", "只有 BIT");
    }

    void testScaleAndLimits()
    {
        expectPointError("PCS1.X,PCS1,测试,4,100,INT16,,,0,0,,1000,0,60,0,,,,,0,", "scale", "非 0");
        expectPointError("PCS1.X,PCS1,测试,4,100,INT16,,,abc,0,,1000,0,60,0,,,,,0,", "scale", "有限值");
        expectPointError("PCS1.X,PCS1,测试,4,100,INT16,,,1,0,,1000,0,60,1,5,10,3,100,0,", "limit_hi", "严格递增");
        expectPointError("PCS1.X,PCS1,测试,4,100,INT16,,,1,0,,1000,0,60,0,,,1000,1200,0,", "alarm_level", "不应配置限值");
        expectPointError("PCS1.X,PCS1,测试,4,100,INT16,,,1,0,,1000,0,60,4,,,,,0,", "alarm_level", "0～3");
    }

    void testPeriodsAndWritable()
    {
        expectPointError("PCS1.X,PCS1,测试,4,100,INT16,,,1,0,,10,0,60,0,,,,,0,", "poll_ms", "50～60000");
        expectPointError("PCS1.X,PCS1,测试,4,100,INT16,,,1,0,,1000,-1,60,0,,,,,0,", "deadband", "不能为负");
        expectPointError("PCS1.X,PCS1,测试,4,100,INT16,,,1,0,,1000,0,-1,0,,,,,0,", "archive_s", "大于等于 1");
        expectPointError("PCS1.X,PCS1,测试,4,100,INT16,,,1,0,,1000,0,60,0,,,,,1,", "writable", "写功能码");
        expectPointError("PCS1.X,PCS1,测试,6,100,INT16,,,1,0,,0,0,0,0,,,,,0,", "writable", "只读点");
        expectPointError("PCS1.X,PCS1,测试,4,100,INT16,,,1,0,,1000,0,60,0,,,,,2,", "writable", "只能填 0 或 1");
    }

    void testDeviceRules()
    {
        const auto loadDevices = [](const std::string& rows) {
            return loadPointTableFromStrings(std::string(kDeviceHeader) + "\n" + rows, std::string(kPointHeader) + "\n");
        };

        CHECK(loadDevices("pcs1,1#变流器,modbus_tcp,127.0.0.1:502,1,,,,,1000,500,2,1,0,\n").ok() == false);
        CHECK(hasError(loadDevices("pcs1,1#变流器,modbus_tcp,127.0.0.1:502,1,,,,,1000,500,2,1,0,\n"), "device_id", "A-Z"));

        const std::string duplicated = std::string(kDeviceRow) + "\n" + kDeviceRow + "\n";
        CHECK(hasError(loadDevices(duplicated), "device_id", "设备号重复"));

        CHECK(hasError(loadDevices("METER1,关口电表,modbus_rtu,COM3,1,,N,8,1,5000,800,2,1,0,\n"), "baud", "必须填波特率"));
        CHECK(hasError(loadDevices("PCS2,2#变流器,modbus_tcp,127.0.0.1:502,1,9600,N,8,1,1000,500,2,1,0,\n"), "baud", "不应填写串口参数"));
        CHECK(hasError(loadDevices("PCS2,2#变流器,modbus_tcp,127.0.0.1:502,0,,,,,1000,500,2,1,0,\n"), "unit_id", "1～247"));
        CHECK(hasError(loadDevices("PCS2,2#变流器,modbus_tcp,127.0.0.1:502,1,,,,,0,500,2,1,0,\n"), "poll_ms", "大于 0"));
        CHECK(hasError(loadDevices("PCS2,2#变流器,modbus_tcp,127.0.0.1:502,1,,,,,1000,500,2,1,2,\n"), "sbo_mode", "只能填"));
        CHECK(hasError(loadDevices("PCS2,2#变流器,modbus_dnp,127.0.0.1:502,1,,,,,1000,500,2,1,0,\n"), "protocol", "modbus_tcp"));
    }

    void testCsvStructure()
    {
        const std::string missingColumn = "point_id,device_id,name,fc,address,data_type,byte_order,bit_index,scale,offset,unit,poll_ms,deadband,archive_s,alarm_level,limit_lolo,limit_lo,limit_hi,limit_hihi,desc";
        const LoadResult missing = loadPointTableFromStrings(std::string(kDeviceHeader) + "\n" + kDeviceRow + "\n",
                                                             missingColumn + "\n" + kValidPoint + "\n");
        CHECK(hasError(missing, "writable", "缺少列"));

        const std::string unknownColumn = std::string(kPointHeader) + ",extra";
        const LoadResult unknown = loadPointTableFromStrings(std::string(kDeviceHeader) + "\n" + kDeviceRow + "\n",
                                                             unknownColumn + "\n" + kValidPoint + ",x\n");
        CHECK(hasError(unknown, "extra", "未知列"));

        const LoadResult unclosedQuote = loadPoints("PCS1.X,PCS1,\"未闭合,4,100,INT16,,,1,0,,1000,0,60,0,,,,,0,\n");
        CHECK(!unclosedQuote.ok());

        const LoadResult shortRow = loadPoints("PCS1.X,PCS1,测试,4,100\n");
        CHECK(!shortRow.ok());

        const LoadResult emptyText = loadPointTableFromStrings("", "");
        CHECK(!emptyText.ok());
        CHECK(hasError(emptyText, "", "缺少表头"));
    }

    void testQuotedAndCrlf()
    {
        const std::string devices = std::string(kDeviceHeader) + "\r\n" + kDeviceRow + "\r\n";
        const std::string points = std::string(kPointHeader) + "\r\nPCS1.X,PCS1,\"含,逗号\",4,100,INT16,,,1,0,,1000,0,60,0,,,,,0,\r\n";
        const LoadResult result = loadPointTableFromStrings(devices, points);
        CHECK(result.ok());
        CHECK(result.table.points.size() == 1);
        CHECK(result.table.points.front().name == "含,逗号");
    }

    void testGeneratedMerge()
    {
        const std::string generated = std::string(kPointHeader) + "\nBMS1.C1.M01.C01.U,BMS1,单体电压,4,1000,UINT16,,,0.001,0,V,1000,0.005,60,2,2.5,2.8,4.2,4.25,0,\n";
        const LoadResult result = loadPoints(std::string(kValidPoint) + "\n", generated);
        // generated 里的点引用了不存在的 BMS1，属于预期内的引用错误
        CHECK(result.table.points.size() == 2);
        CHECK(hasError(result, "device_id", "不存在的设备"));

        const std::string devices = std::string(kDeviceHeader) + "\n" + kDeviceRow + "\nBMS1,1#电池簇,modbus_tcp,127.0.0.1:503,1,,,,,1000,500,2,1,0,\n";
        const LoadResult merged = loadPointTableFromStrings(devices, std::string(kPointHeader) + "\n" + kValidPoint + "\n", generated);
        CHECK(merged.ok());
        CHECK(merged.table.points.size() == 2);
    }

    void testCollectAllErrors()
    {
        const std::string rows = "PCS1.A,PCS1,测试,3,100,BOOL,,,1,0,,1000,0,60,0,,,,,0,\n"
                                 "PCS1.B,PCS1,测试,4,100,INT32,,,1,0,,1000,0,60,0,,,,,0,\n";
        const LoadResult result = loadPoints(rows);
        CHECK(result.errors.size() >= 2);
    }

    void testRegisterCountAndErrorText()
    {
        CHECK(registerCount(DataType::Bool) == 0);
        CHECK(registerCount(DataType::Bit) == 1);
        CHECK(registerCount(DataType::Int16) == 1);
        CHECK(registerCount(DataType::UInt16) == 1);
        CHECK(registerCount(DataType::Int32) == 2);
        CHECK(registerCount(DataType::Float32) == 2);
        CHECK(registerCount(DataType::Float64) == 4);

        const LoadError error{"points.csv", 12, "address", "协议地址必须在 0～65535"};
        CHECK(error.toString() == "points.csv:12 [address] 协议地址必须在 0～65535");
    }
}

int main()
{
    testValidLoad();
    testRtuDevice();
    testReferenceAndIdentity();
    testAddressAndType();
    testByteOrderAndBitIndex();
    testScaleAndLimits();
    testPeriodsAndWritable();
    testDeviceRules();
    testCsvStructure();
    testQuotedAndCrlf();
    testGeneratedMerge();
    testCollectAllErrors();
    testRegisterCountAndErrorText();

    std::printf("checks=%d failures=%d\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
