#include "scenario.h"
#include "slave_model.h"

#include <cstdio>
#include <string>

#include "simess/core/point_table.h"
#include "simess/proto/modbus.h"

using namespace simess::sim;
using simess::proto::Bytes;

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

    Bytes fromHex(const std::string& text)
    {
        Bytes out;
        int high = -1;
        for (char c : text)
        {
            int value = -1;
            if (c >= '0' && c <= '9') value = c - '0';
            else if (c >= 'A' && c <= 'F') value = c - 'A' + 10;
            else if (c >= 'a' && c <= 'f') value = c - 'a' + 10;
            else continue;

            if (high < 0)
            {
                high = value;
            }
            else
            {
                out.push_back(static_cast<std::uint8_t>(high * 16 + value));
                high = -1;
            }
        }
        return out;
    }

    const char* const kDevices =
        "device_id,name,protocol,endpoint,unit_id,baud,parity,data_bits,stop_bits,poll_ms,timeout_ms,retries,enabled,sbo_mode,desc\n"
        "PCS1,1#变流器,modbus_tcp,127.0.0.1:502,1,,,,,1000,500,2,1,0,\n";

    const char* const kPoints =
        "point_id,device_id,name,fc,address,data_type,byte_order,bit_index,scale,offset,unit,poll_ms,deadband,archive_s,"
        "alarm_level,limit_lolo,limit_lo,limit_hi,limit_hihi,writable,desc\n"
        "PCS1.P_AC,PCS1,有功功率,4,100,INT16,,,0.1,0,kW,1000,0.5,60,1,,,1000,1200,0,\n"
        "PCS1.ENERGY,PCS1,累计电量,4,110,INT32,ABCD,,1,0,kWh,1000,0,60,0,,,,,0,\n"
        "PCS1.RUN,PCS1,运行状态,2,0,BOOL,,,1,0,,100,0,0,0,,,,,0,\n"
        "PCS1.CMD_START,PCS1,启动命令,5,0,BOOL,,,1,0,,0,0,0,0,,,,,1,\n"
        "PCS1.P_SET,PCS1,功率设定,6,200,INT16,,,0.1,0,kW,0,0,0,0,,,,,1,\n"
        "PCS1.FAULT,PCS1,故障字,4,2100,BIT,,0,1,0,,100,0,0,3,,,,,0,\n";

    simess::core::PointTable loadTable()
    {
        const simess::core::LoadResult result = simess::core::loadPointTableFromStrings(kDevices, kPoints);
        CHECK(result.ok());
        return result.table;
    }

    void testReads()
    {
        SlaveModel model(loadTable(), 1);

        // 输入寄存器 100 初值 0 kW，原始值 0
        CHECK(model.handleRequest(1, fromHex("04 00 64 00 01")) == fromHex("04 02 00 00"));
        // 未映射地址返回异常码 02
        CHECK(model.handleRequest(1, fromHex("04 01 F4 00 01")) == fromHex("84 02"));
        // 离散输入与线圈初值为 0
        CHECK(model.handleRequest(1, fromHex("02 00 00 00 01")) == fromHex("02 01 00"));
        CHECK(model.handleRequest(1, fromHex("01 00 00 00 01")) == fromHex("01 01 00"));
        // 未知从站不响应
        CHECK(model.handleRequest(2, fromHex("04 00 64 00 01")).empty());
    }

    void testWrites()
    {
        SlaveModel model(loadTable(), 1);

        CHECK(model.handleRequest(1, fromHex("06 00 C8 04 D2")) == fromHex("06 00 C8 04 D2"));
        CHECK(model.handleRequest(1, fromHex("03 00 C8 00 01")) == fromHex("03 02 04 D2"));

        CHECK(model.handleRequest(1, fromHex("05 00 00 FF 00")) == fromHex("05 00 00 FF 00"));
        CHECK(model.handleRequest(1, fromHex("01 00 00 00 01")) == fromHex("01 01 01"));

        // 写未映射地址返回异常码 02
        CHECK(model.handleRequest(1, fromHex("06 01 F4 00 01")) == fromHex("86 02"));

        // 结构非法的请求返回异常码 03
        CHECK(model.handleRequest(1, fromHex("03 00")) == fromHex("83 03"));
    }

    void testEngineeringRoundTrip()
    {
        SlaveModel model(loadTable(), 1);

        CHECK(model.setEngineeringValue("PCS1.P_AC", 12.5));
        double value = 0.0;
        CHECK(model.engineeringValue("PCS1.P_AC", value));
        CHECK(value > 12.499 && value < 12.501);
        // 12.5 kW / 0.1 = 125
        CHECK(model.handleRequest(1, fromHex("04 00 64 00 01")) == fromHex("04 02 00 7D"));

        // INT32 按 ABCD 拆成两个寄存器
        CHECK(model.setEngineeringValue("PCS1.ENERGY", 305419896.0));
        CHECK(model.handleRequest(1, fromHex("04 00 6E 00 02")) == fromHex("04 04 12 34 56 78"));

        // 位域写入最低位
        CHECK(model.setEngineeringValue("PCS1.FAULT", 1.0));
        CHECK(model.handleRequest(1, fromHex("04 08 34 00 01")) == fromHex("04 02 00 01"));

        CHECK(!model.setEngineeringValue("PCS1.NOT_EXIST", 1.0));
    }

    void testFaultInjection()
    {
        SlaveModel model(loadTable(), 1);

        model.faults().rejectWrites = true;
        CHECK(model.handleRequest(1, fromHex("06 00 C8 04 D2")) == fromHex("06 00 C8 04 D2"));
        CHECK(model.handleRequest(1, fromHex("03 00 C8 00 01")) == fromHex("03 02 00 00"));
        model.faults().rejectWrites = false;

        model.faults().forceException = true;
        model.faults().exceptionCode = 4;
        CHECK(model.handleRequest(1, fromHex("03 00 C8 00 01")) == fromHex("83 04"));
        model.faults().forceException = false;

        model.faults().silent = true;
        CHECK(model.handleRequest(1, fromHex("03 00 C8 00 01")).empty());
        model.faults().silent = false;

        CHECK(model.handleRequest(1, fromHex("03 00 C8 00 01")) == fromHex("03 02 00 00"));
    }

    void testTickDeterminism()
    {
        const simess::core::PointTable table = loadTable();

        SlaveModel first(table, 7);
        SlaveModel second(table, 7);
        SlaveModel other(table, 8);

        for (int i = 0; i < 50; ++i)
        {
            first.tick();
            second.tick();
            other.tick();
        }

        double a = 0.0;
        double b = 0.0;
        double c = 0.0;
        CHECK(first.engineeringValue("PCS1.P_AC", a));
        CHECK(second.engineeringValue("PCS1.P_AC", b));
        CHECK(other.engineeringValue("PCS1.P_AC", c));
        CHECK(a == b);
        CHECK(a != c);

        // 未识别量纲的点不演化
        double energy = 0.0;
        CHECK(first.engineeringValue("PCS1.ENERGY", energy));
        CHECK(energy == 0.0);
    }

    void testScenarioParsing()
    {
        std::vector<std::string> errors;
        const std::vector<ScenarioEvent> events = parseScenario(
            "# 注释\n"
            "0 set PCS1.P_AC 120.5\n"
            "5 delay 500\n"
            "10 exception 2\n"
            "12 reject on\n"
            "15 silent off\n"
            "18 drop\n"
            "20 clear\n"
            "30 stop\n",
            errors);

        CHECK(errors.empty());
        CHECK(events.size() == 8);
        CHECK(events.front().action == ScenarioAction::Set);
        CHECK(events.front().pointId == "PCS1.P_AC");
        CHECK(events.front().value == 120.5);
        CHECK(events.back().action == ScenarioAction::Stop);
        CHECK(events.back().timeSeconds == 30.0);

        std::vector<std::string> badErrors;
        const std::vector<ScenarioEvent> bad = parseScenario(
            "0 jump 1\n"
            "abc set PCS1.P_AC 1\n"
            "1 set PCS1.P_AC\n"
            "2 exception 99\n"
            "3 delay -5\n",
            badErrors);
        CHECK(bad.empty());
        CHECK(badErrors.size() == 5);
    }
}

int main()
{
    testReads();
    testWrites();
    testEngineeringRoundTrip();
    testFaultInjection();
    testTickDeterminism();
    testScenarioParsing();

    std::printf("checks=%d failures=%d\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
