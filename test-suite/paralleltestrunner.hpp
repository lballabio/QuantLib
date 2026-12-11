/* -*- mode: c++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

/*
 Copyright (C) 2016 Klaus Spanderen

 This file is part of QuantLib, a free-software/open-source library
 for financial quantitative analysts and developers - http://quantlib.org/

 QuantLib is free software: you can redistribute it and/or modify it
 under the terms of the QuantLib license.  You should have received a
 copy of the license along with this program; if not, please email
 <quantlib-dev@lists.sf.net>. The license is also available online at
 <https://www.quantlib.org/license.shtml>.

 This program is distributed in the hope that it will be useful, but WITHOUT
 ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS
 FOR A PARTICULAR PURPOSE.  See the license for more details.
*/

/*
 Examples:
  1. Start with 12 worker processes
    ./quantlib-test-suite --log_level=message --report_level=short
                           --build_info=yes -- --nProc=12
  2. If parameter "--nProc" is omitted then the number
     of worker processes will be equal to the number of CPU cores.
 */


#ifndef quantlib_parallel_test_runner_hpp
#define quantlib_parallel_test_runner_hpp


#include <ql/types.hpp>
#include <ql/errors.hpp>

#ifdef VERSION
/* This comes from ./configure, and for some reason it interferes with
   the internals of the unit test library in Boost 1.63. */
#undef VERSION
#endif

#include <boost/asio.hpp>
#if BOOST_VERSION >= 108800
#include <boost/process/v1/system.hpp>
#include <boost/process/v1/args.hpp>
namespace bp = boost::process::v1;
#else
#include <boost/process.hpp>
namespace bp = boost::process;
#endif
#include <boost/algorithm/string.hpp>

#define BOOST_TEST_NO_MAIN 1
#include <boost/test/included/unit_test.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <deque>
#include <fstream>
#include <iomanip>
#include <limits>
#include <list>
#include <map>
#include <memory>
#include <optional>
#include <random>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <utility>
#include <vector>

using boost::unit_test::test_results;
using namespace boost::unit_test_framework;


namespace {
    using boost::asio::ip::tcp;

    constexpr std::size_t tokenLength = 32;
    constexpr std::uint32_t maxLogSize = 16U * 1024U * 1024U;
    const char* const tokenEnvVar = "QL_TEST_RUNNER_TOKEN";

    int worker(const char* exe, const std::vector<std::string>& args) {
        return bp::system(exe, bp::args=args);
    }

    std::string generateToken() {
        std::random_device rd;
        std::mt19937_64 gen(rd());
        std::uniform_int_distribution<std::uint64_t> dist;
        std::ostringstream oss;
        oss << std::hex << std::setfill('0')
            << std::setw(16) << dist(gen)
            << std::setw(16) << dist(gen);
        return oss.str();
    }

    void setEnvVar(const char* name, const std::string& value) {
#ifdef _WIN32
        _putenv_s(name, value.c_str());
#else
        setenv(name, value.c_str(), 1);
#endif
    }

    counter_t test_enabled(test_unit_id id) {
        test_case_counter tcc;
        boost::unit_test::traverse_test_tree(id, tcc);

        return tcc.p_count;
    }

    class TestCaseCollector : public test_tree_visitor {
      public:
        typedef std::map<test_unit_id, std::list<test_unit_id> > id_map_t;

        const id_map_t& map() const { return idMap_; }
        test_unit_id testSuiteId() const { return testSuiteId_; }

        bool visit(test_unit const& tu) override {
            if (tu.p_parent_id == framework::master_test_suite().p_id) {
                BOOST_TEST_MESSAGE(tu.p_name.get());
                QL_REQUIRE(!tu.p_name.get().compare("QuantLibTests"),
                           "could not find QuantLib test suite");

                testSuiteId_ = tu.p_id;
            }
            return test_tree_visitor::visit(tu);
        }

        void visit(test_case const& tc) override {
            if (test_enabled(tc.p_id) != 0u)
                idMap_[tc.p_parent_id].push_back(tc.p_id);
        }

        std::list<test_unit_id>::size_type numberOfTests() const {
            std::list<test_unit_id>::size_type n = 0;
            for (const auto& entry : idMap_)
                n += entry.second.size();

            return n;
        }
      private:
        id_map_t idMap_;
        test_unit_id testSuiteId_ = INV_TEST_UNIT_ID;
    };

    class TestCaseReportAggregator : public test_tree_visitor {
      public:
        void test_suite_finish(test_suite const& ts) override {
            results_collect_helper ch(s_rc_impl().m_results_store[ts.p_id], ts);
            traverse_test_tree(ts, ch);
        }
    };

    struct TestCaseId {
        test_unit_id id;
        bool terminate;
    };

    struct TestResultHeader {
        test_unit_id id;
        double time;
        test_results results;
        std::uint32_t logSize;
    };

    std::string extractFilteredLog(std::stringstream& s) {
        std::ostringstream filtered;
        std::vector<std::string> tok;
        const std::string lines = s.str();
        boost::split(tok, lines, boost::is_any_of("\n"));

        for (const auto& line : tok) {
            if (!line.empty() && line != "Running 1 test case...") {
                filtered << line << '\n';
            }
        }

        s.str(std::string());
        return filtered.str();
    }

    std::ostream& log_stream() {
        return s_log_impl().m_log_formatter_data.front().stream();
    }

    class TestServer;

    class WorkerSession : public std::enable_shared_from_this<WorkerSession> {
      public:
        WorkerSession(tcp::socket socket, TestServer& server)
        : socket_(std::move(socket)), server_(server) {}

        void start() {
            auto self = shared_from_this();
            boost::asio::async_read(
                socket_, boost::asio::buffer(tokenBuf_),
                [this, self](const boost::system::error_code& ec, std::size_t) {
                    onTokenRead(ec);
                });
        }

        void sendTask(test_unit_id id, bool terminate) {
            outgoingTask_ = TestCaseId{id, terminate};
            auto self = shared_from_this();
            boost::asio::async_write(
                socket_, boost::asio::buffer(&outgoingTask_, sizeof(outgoingTask_)),
                [this, self, terminate](const boost::system::error_code& ec, std::size_t) {
                    if (ec) {
                        handleDisconnect();
                        return;
                    }
                    if (terminate) {
                        closeSocket();
                        return;
                    }
                    readResultHeader();
                });
        }

        void closeSocket() {
            boost::system::error_code ec;
            socket_.shutdown(tcp::socket::shutdown_both, ec);
            socket_.close(ec);
        }

        std::optional<test_unit_id> currentTest() const { return currentTest_; }
        void setCurrentTest(test_unit_id id) { currentTest_ = id; }
        void clearCurrentTest() { currentTest_.reset(); }

      private:
        void onTokenRead(const boost::system::error_code& ec);
        void handleDisconnect();

        void readResultHeader() {
            auto self = shared_from_this();
            incomingHeader_ = TestResultHeader{};
            boost::asio::async_read(
                socket_, boost::asio::buffer(&incomingHeader_, sizeof(incomingHeader_)),
                [this, self](const boost::system::error_code& ec, std::size_t) {
                    if (ec) {
                        handleDisconnect();
                        return;
                    }
                    if (incomingHeader_.logSize > maxLogSize) {
                        handleDisconnect();
                        return;
                    }
                    if (incomingHeader_.logSize > 0) {
                        incomingLog_.resize(incomingHeader_.logSize);
                        boost::asio::async_read(
                            socket_,
                            boost::asio::buffer(&incomingLog_[0], incomingLog_.size()),
                            [this, self](const boost::system::error_code& ec2, std::size_t) {
                                if (ec2) {
                                    handleDisconnect();
                                    return;
                                }
                                onResultReceived();
                            });
                    } else {
                        incomingLog_.clear();
                        onResultReceived();
                    }
                });
        }

        void onResultReceived();

        tcp::socket socket_;
        TestServer& server_;
        std::optional<test_unit_id> currentTest_;
        std::array<char, tokenLength> tokenBuf_{};
        TestCaseId outgoingTask_{};
        TestResultHeader incomingHeader_{};
        std::string incomingLog_;
    };

    class TestServer {
      public:
        TestServer(boost::asio::io_context& io,
                   std::string token,
                   std::deque<test_unit_id> pendingTests,
                   std::map<std::string, QuantLib::Time>& runTimeLog,
                   std::ostream& logStream,
                   std::size_t activeWorkers)
        : acceptor_(io, tcp::endpoint(boost::asio::ip::address_v4::loopback(), 0)),
          token_(std::move(token)),
          pendingTests_(std::move(pendingTests)),
          runTimeLog_(runTimeLog),
          logStream_(logStream),
          activeWorkers_(activeWorkers) {
            if (activeWorkers_ == 0) {
                markRemainingTestsAborted("no worker processes started");
                boost::system::error_code ec;
                acceptor_.close(ec);
            } else {
                startAccept();
            }
        }

        unsigned short port() const {
            return acceptor_.local_endpoint().port();
        }

        const std::string& token() const { return token_; }

        void onAuthenticated(const std::shared_ptr<WorkerSession>& session) {
            sessions_.insert(session);
            assignNextTest(session);
        }

        void onResult(const std::shared_ptr<WorkerSession>& session,
                      const TestResultHeader& header,
                      const std::string& log) {
            session->clearCurrentTest();
            if (!log.empty()) {
                logStream_ << log << std::flush;
            }
            boost::unit_test::s_rc_impl().m_results_store[header.id] = header.results;
            runTimeLog_[framework::get(header.id, TUT_ANY).p_name] = header.time;
            assignNextTest(session);
        }

        void onSessionDisconnected(const std::shared_ptr<WorkerSession>& session) {
            if (auto testId = session->currentTest()) {
                session->clearCurrentTest();
                markTestAborted(*testId, "worker crashed");
            }
            sessions_.erase(session);
            session->closeSocket();
        }

        void onWorkerProcessExited() {
            if (activeWorkers_ > 0)
                --activeWorkers_;

            if (activeWorkers_ == 0) {
                markRemainingTestsAborted("all workers terminated");
                boost::system::error_code ec;
                acceptor_.close(ec);
                for (const auto& session : sessions_) {
                    if (auto testId = session->currentTest()) {
                        session->clearCurrentTest();
                        markTestAborted(*testId, "worker terminated");
                    }
                    session->closeSocket();
                }
                sessions_.clear();
            }
        }

      private:
        void startAccept() {
            acceptor_.async_accept(
                [this](const boost::system::error_code& ec, tcp::socket socket) {
                    if (!ec) {
                        auto session = std::make_shared<WorkerSession>(std::move(socket), *this);
                        session->start();
                    }
                    if (acceptor_.is_open()) {
                        startAccept();
                    }
                });
        }

        void assignNextTest(const std::shared_ptr<WorkerSession>& session) {
            if (!pendingTests_.empty()) {
                const test_unit_id id = pendingTests_.front();
                pendingTests_.pop_front();
                session->setCurrentTest(id);
                session->sendTask(id, false);
            } else {
                sessions_.erase(session);
                session->sendTask(0, true);
            }
        }

        void markTestAborted(test_unit_id id, const char* reason) {
            const auto& tu = framework::get(id, TUT_CASE);
            logStream_ << "Test case \"" << tu.p_name.get()
                       << "\" aborted (" << reason << ")" << std::endl;
            boost::unit_test::results_collector.test_unit_start(tu);
            boost::unit_test::results_collector.test_unit_aborted(tu);
            boost::unit_test::results_collector.test_unit_finish(tu, 0);
        }

        void markRemainingTestsAborted(const char* reason) {
            while (!pendingTests_.empty()) {
                const test_unit_id id = pendingTests_.front();
                pendingTests_.pop_front();
                markTestAborted(id, reason);
            }
        }

        tcp::acceptor acceptor_;
        std::string token_;
        std::deque<test_unit_id> pendingTests_;
        std::map<std::string, QuantLib::Time>& runTimeLog_;
        std::ostream& logStream_;
        std::size_t activeWorkers_;
        std::set<std::shared_ptr<WorkerSession>> sessions_;
    };

    inline void WorkerSession::onTokenRead(const boost::system::error_code& ec) {
        if (ec || std::string(tokenBuf_.data(), tokenBuf_.size()) != server_.token()) {
            closeSocket();
            return;
        }
        server_.onAuthenticated(shared_from_this());
    }

    inline void WorkerSession::handleDisconnect() {
        server_.onSessionDisconnected(shared_from_this());
    }

    inline void WorkerSession::onResultReceived() {
        server_.onResult(shared_from_this(), incomingHeader_, incomingLog_);
    }
}


test_suite* init_unit_test_suite(int, char* []);

int main(int argc, char* argv[])
{
    using QuantLib::Time;

    const char* const profileFileName = ".unit_test_profile.txt";
    const std::string clientModePrefix = "--client_mode=";

    unsigned short port = 0;
    bool clientMode = false;
    if (argc > 1) {
        const std::string lastArg(argv[argc - 1]);
        if (lastArg.compare(0, clientModePrefix.size(), clientModePrefix) == 0) {
            clientMode = true;
            port = static_cast<unsigned short>(
                std::stoul(lastArg.substr(clientModePrefix.size())));
        }
    }

    try {
        if (!clientMode) {
            std::map<std::string, Time> runTimeLog;

            std::ifstream in(profileFileName);
            if (in.good()) {
                // NOLINTNEXTLINE(readability-implicit-bool-conversion)
                for (std::string line; std::getline(in, line);) {
                    std::vector<std::string> tok;
                    boost::split(tok, line, boost::is_any_of(":"));

                    QL_REQUIRE(tok.size() == 2,
                        "every line should consists of two entries");
                    runTimeLog[tok[0]] = std::stod(tok[1]);
                }
            }
            in.close();

            auto nProc = std::thread::hardware_concurrency();
            if (nProc == 0)
                nProc = 1;

            std::vector<std::string> workerArgs;
            std::vector<char*> localArgs(1, argv[0]);

            for (int i = 1; i < argc; ++i) {
                const std::string arg(argv[i]);

                // check for number of processes
                std::vector<std::string> tok;
                boost::split(tok, arg, boost::is_any_of("="));
                if (tok[0] == "--nProc" && tok.size() == 2) {
                    nProc = std::stoul(tok[1]);
                    if (nProc == 0)
                        nProc = 1;
                }
                else if (tok[0] != "--build_info") {
                    if (tok[0] != "--run_test")
                        workerArgs.push_back(argv[i]);
                    localArgs.push_back(argv[i]);
                }
            }

            framework::init(init_unit_test_suite,
                            localArgs.size(), &localArgs[0]);
            framework::finalize_setup_phase();

            framework::impl::s_frk_state().deduce_run_status(
                framework::master_test_suite().p_id);

            TestCaseCollector tcc;
            traverse_test_tree(framework::master_test_suite(), tcc, true);

            log_stream() << "Total number of test cases: "
                << tcc.numberOfTests() << std::endl;
            log_stream() << "Total number of worker processes: "
                << nProc << std::endl;

            // run root test cases in master process
            const std::list<test_unit_id> qlRoot = (tcc.map().count(tcc.testSuiteId())) != 0u ?
                                                       tcc.map().find(tcc.testSuiteId())->second :
                                                       std::list<test_unit_id>();

            std::multimap<Time, test_unit_id> testsSortedByRunTime;

            for (const auto& entry : tcc.map()) {
                if (entry.first != tcc.testSuiteId()) {
                    for (const test_unit_id testId : entry.second) {
                        const std::string name
                            = framework::get(testId, TUT_ANY).p_name;

                        if (runTimeLog.count(name) != 0u) {
                            testsSortedByRunTime.insert(
                                std::make_pair(runTimeLog[name], testId));
                        }
                        else {
                            testsSortedByRunTime.insert(
                                std::make_pair((std::numeric_limits<Time>::max)(), testId));
                        }
                    }
                }
            }

            std::deque<test_unit_id> ids;
            for (const auto& entry : testsSortedByRunTime) {
                ids.push_front(entry.second);
            }
            QL_REQUIRE(ids.size() + qlRoot.size() == tcc.numberOfTests(),
                "missing test case in distribution list");

            testsSortedByRunTime.clear();

            if (!ids.empty()) {
                const std::string token = generateToken();
                setEnvVar(tokenEnvVar, token);

                const std::size_t numWorkers =
                    std::min<std::size_t>(nProc, ids.size());

                boost::asio::io_context io;
                TestServer server(io, token, std::move(ids),
                                  runTimeLog, log_stream(), numWorkers);

                workerArgs.push_back(clientModePrefix + std::to_string(server.port()));

                std::vector<std::thread> threadGroup;
                threadGroup.reserve(numWorkers);
                for (std::size_t i = 0; i < numWorkers; ++i) {
                    threadGroup.emplace_back([&, exe = argv[0]]() {
                        worker(exe, workerArgs);
                        boost::asio::post(io, [&server]() {
                            server.onWorkerProcessExited();
                        });
                    });
                }

                io.run();

                for (auto& thread : threadGroup) {
                    thread.join();
                }
            }

            TestCaseReportAggregator tca;
            traverse_test_tree(framework::master_test_suite(), tca, true);

            results_reporter::make_report();

            std::ofstream out(
                profileFileName, std::ios::out | std::ios::trunc);
            out << std::setprecision(6);
            for (const auto& entry : runTimeLog) {
                out << entry.first << ":" << entry.second << std::endl;
            }
            out.close();
        }
        else {
            const char* tokenEnv = std::getenv(tokenEnvVar);
            QL_REQUIRE(tokenEnv != nullptr, "missing test runner token");
            const std::string token(tokenEnv);
            QL_REQUIRE(token.size() == tokenLength, "invalid test runner token");

            std::stringstream logBuf;
            std::streambuf* const oldBuf = log_stream().rdbuf();
            log_stream().rdbuf(logBuf.rdbuf());

            framework::init(init_unit_test_suite, argc - 1, argv);
            framework::finalize_setup_phase();

            framework::impl::s_frk_state().deduce_run_status(
                framework::master_test_suite().p_id);

            logBuf.str(std::string());

            boost::asio::io_context io;
            tcp::socket socket(io);
            socket.connect(tcp::endpoint(boost::asio::ip::address_v4::loopback(), port));

            boost::asio::write(socket, boost::asio::buffer(token));

            for (;;) {
                TestCaseId task{};
                boost::asio::read(socket, boost::asio::buffer(&task, sizeof(task)));
                if (task.terminate)
                    break;

                auto startTime = std::chrono::steady_clock::now();
                framework::run(task.id, false);
                auto stopTime = std::chrono::steady_clock::now();

                const double T = std::chrono::duration_cast<std::chrono::microseconds>(
                    stopTime - startTime).count() * 1e-6;

                const std::string logStr = extractFilteredLog(logBuf);

                TestResultHeader header{};
                header.id = task.id;
                header.time = T;
                header.results = boost::unit_test::results_collector.results(task.id);
                header.logSize = static_cast<std::uint32_t>(logStr.size());

                std::array<boost::asio::const_buffer, 2> bufs = {
                    boost::asio::buffer(&header, sizeof(header)),
                    boost::asio::buffer(logStr)
                };
                boost::asio::write(socket, bufs);
            }

            log_stream().rdbuf(oldBuf);
            boost::system::error_code ec;
            socket.shutdown(tcp::socket::shutdown_both, ec);
            socket.close(ec);
        }
    }
    catch (QuantLib::Error& ex) {
        std::cerr << "QuantLib exception: " << ex.what() << std::endl;
        return boost::exit_exception_failure;
    }
    catch (boost::system::system_error& ex) {
        std::cerr << "system exception: " << ex.what() << std::endl;
        return boost::exit_exception_failure;
    }
    catch (framework::nothing_to_test const&) {
        return boost::exit_success;
    }
    catch (framework::internal_error const& ex) {
        results_reporter::get_stream()
            << "Boost.Test framework internal error: "
            << ex.what() << std::endl;

        return boost::exit_exception_failure;
    }
    catch (framework::setup_error const& ex) {
        results_reporter::get_stream() << "Test setup error: "
            << ex.what() << std::endl;

        return boost::exit_exception_failure;
    }
    catch (...) {
        results_reporter::get_stream()
            << "Boost.Test framework internal error: unknown reason"
            << std::endl;

        return boost::exit_exception_failure;
    }

    framework::shutdown();

    return !runtime_config::get<bool>(runtime_config::btrt_result_code)
        ? boost::exit_success
        : results_collector.results(
            framework::master_test_suite().p_id).result_code();
}

#endif
