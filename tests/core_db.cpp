#include "core_stage.h"

namespace xiaotu::test_core {

void stage_random_tokens() {
        const auto token = xiaotu::random_hex(32);
        check(token.size() == 64, "random_hex(32) 应输出 64 个十六进制字符");
        bool all_hex = true;
        for (const char ch : token) {
          if (std::isxdigit(static_cast<unsigned char>(ch)) == 0) {
            all_hex = false;
          }
        }
        check(all_hex, "random_hex 输出应全部是十六进制字符");
        std::set<std::string> seen;
        for (int i = 0; i < 256; ++i) {
          seen.insert(xiaotu::random_hex(32));
        }
        check(seen.size() == 256, "连续生成的 256 个令牌应互不重复");
}

void stage_db_pool_timeouts(const fs::path& dir) {
        xiaotu::Db pool_db(dir / "pool.db", 1, std::chrono::milliseconds(80));
        std::latch started(1);
        std::thread holder([&] {
          pool_db.read([&](xiaotu::Conn&) {
            started.count_down();
            std::this_thread::sleep_for(std::chrono::milliseconds(400));
          });
        });
        started.wait();
        bool busy = false;
        try {
          pool_db.read([](xiaotu::Conn&) {});
        } catch (const xiaotu::AppError& error) {
          busy = error.code() == "DB_BUSY";
        }
        holder.join();
        check(busy, "读连接占满时应在超时后报 DB_BUSY");

        // 写锁同理：占住写连接时，其他写入不能无限排队。
        std::latch writing(1);
        std::thread writer([&] {
          pool_db.write([&](xiaotu::Conn&) {
            writing.count_down();
            std::this_thread::sleep_for(std::chrono::milliseconds(400));
          });
        });
        writing.wait();
        bool write_busy = false;
        try {
          pool_db.write([](xiaotu::Conn&) {});
        } catch (const xiaotu::AppError& error) {
          write_busy = error.code() == "DB_BUSY";
        }
        writer.join();
        check(write_busy, "写连接占用时应在超时后报 DB_BUSY");
}

void stage_durable_transactions(const fs::path& dir) {
        xiaotu::Db ddb(dir / "durable.db", 2);
        xiaotu::migrate(ddb);
        check(ddb.durability_text().find("synchronous=NORMAL") != std::string::npos,
              "默认写事务档位应为 synchronous=NORMAL");
        bool committed = false;
        try {
          ddb.write_durable([](xiaotu::Conn& conn) {
            xiaotu::exec_sql(conn, "CREATE TABLE durable_probe(x INTEGER);");
            xiaotu::exec_sql(conn, "INSERT INTO durable_probe VALUES (1);");
          });
          committed = true;
        } catch (const xiaotu::AppError&) {
          committed = false;
        }
        check(committed, "write_durable 事务应能提交");
        check(ddb.durability_text().find("synchronous=NORMAL") != std::string::npos,
              "write_durable 提交后应恢复 synchronous=NORMAL");
        ddb.read([](xiaotu::Conn& conn) {
          xiaotu::Stmt stmt(conn, "SELECT COUNT(*) FROM durable_probe;");
          check(stmt.step() && stmt.i64(0) == 1, "write_durable 提交的数据应可读回");
        });

        bool rolled_back = false;
        try {
          ddb.write_durable([](xiaotu::Conn& conn) {
            xiaotu::exec_sql(conn, "INSERT INTO durable_probe VALUES (2);");
            throw xiaotu::AppError("PROBE", "rollback probe");
          });
        } catch (const xiaotu::AppError&) {
          rolled_back = true;
        }
        check(rolled_back, "write_durable 应把异常向上抛出");
        check(ddb.durability_text().find("synchronous=NORMAL") != std::string::npos,
              "write_durable 异常后应恢复 synchronous=NORMAL");
        ddb.read([](xiaotu::Conn& conn) {
          xiaotu::Stmt stmt(conn, "SELECT COUNT(*) FROM durable_probe;");
          check(stmt.step() && stmt.i64(0) == 1, "write_durable 异常后应回滚");
        });
}

}  // namespace xiaotu::test_core
