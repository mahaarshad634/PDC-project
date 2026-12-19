#include "common.h"
#include "weather_analysis.h"
#include "httplib.h"
#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <condition_variable>
#include <deque>
#include <fstream>
#include <functional>
#include <iostream>
#include <mutex>
#include <sstream>
#include <string>
#include <ctime>
#include <exception>
#include <thread>
#include <vector>

namespace
{
    constexpr int HTTP_PORT = 8081;
    const std::string API_TOKEN =
        []()
        {
            const char* value = std::getenv("WEATHER_API_TOKEN");
            return value ? std::string(value) : std::string();
        }();

    std::mutex outputMutex;
    std::ofstream weatherCsv;
    int storedCount = 0;
    int rejectedCount = 0;
    std::vector<Reading> recentReadings;
    Reading latestReadings[CITY_COUNT];
    Reading liveLatestReadings[CITY_COUNT];
    bool hasLatestReading[CITY_COUNT] = {false, false, false};
    bool hasLiveLatestReading[CITY_COUNT] = {false, false, false};
    const char* latestSource[CITY_COUNT] =
        {"Disconnected", "Disconnected", "Disconnected"};
    std::string latestTimestamp[CITY_COUNT];
    bool cityConnected[CITY_COUNT] = {false, false, false};
    int cityConnectionCount[CITY_COUNT] = {0, 0, 0};
    std::string cityConnectionSource[CITY_COUNT];
    Result parallelStats;

    std::string jsonEscape(const std::string& value)
    {
        std::string escaped;
        for (unsigned char character : value)
        {
            switch (character)
            {
                case '"':
                    escaped += "\\\"";
                    break;
                case '\\':
                    escaped += "\\\\";
                    break;
                case '\b':
                    escaped += "\\b";
                    break;
                case '\f':
                    escaped += "\\f";
                    break;
                case '\n':
                    escaped += "\\n";
                    break;
                case '\r':
                    escaped += "\\r";
                    break;
                case '\t':
                    escaped += "\\t";
                    break;
                default:
                    if (character < 0x20)
                    {
                        char escapedCharacter[7];
                        std::snprintf(escapedCharacter,
                                      sizeof escapedCharacter,
                                      "\\u%04x", character);
                        escaped += escapedCharacter;
                    }
                    else
                    {
                        escaped += static_cast<char>(character);
                    }
            }
        }
        return escaped;
    }

    std::string timestampFromLine(const std::string& line)
    {
        const size_t firstComma = line.find(',');
        const size_t secondComma = line.find(',', firstComma + 1);
        if (firstComma == std::string::npos
            || secondComma == std::string::npos)
        {
            return std::string();
        }
        return line.substr(firstComma + 1, secondComma - firstComma - 1);
    }

    void addRecentReading(const Reading& reading)
    {
        if (recentReadings.size() >= 10000)
        {
            recentReadings.erase(recentReadings.begin());
        }
        recentReadings.push_back(reading);
    }

    void printAlerts(const Reading& reading)
    {
        const AlertFlags alerts = getAlerts(reading);

        if (alerts.heat)
        {
            std::cout << "  ALERT: Heat";
        }
        if (alerts.cold)
        {
            std::cout << "  ALERT: Cold";
        }
        if (alerts.heavyRain)
        {
            std::cout << "  ALERT: Heavy rain";
        }
        if (alerts.highWind)
        {
            std::cout << "  ALERT: High wind";
        }
        if (alerts.highHumidity)
        {
            std::cout << "  ALERT: High humidity";
        }
        if (alerts.fog)
        {
            std::cout << "  ALERT: Fog";
        }
        std::cout << '\n';
    }

    class ClientThreadPool
    {
    public:
        explicit ClientThreadPool(size_t threadCount)
            : inFlight(0),
              stopping(false)
        {
            for (size_t index = 0; index < threadCount; ++index)
            {
                workers.emplace_back([this]
                {
                    while (true)
                    {
                        std::function<void()> task;
                        {
                            // The mutex protects the queue and in-flight count.
                            // The condition variable lets workers wait without
                            // busy-looping and wakes them when work is queued.
                            std::unique_lock<std::mutex> lock(poolMutex);
                            workAvailable.wait(lock, [this]
                            {
                                return stopping || !tasks.empty();
                            });
                            if (stopping && tasks.empty())
                            {
                                return;
                            }
                            task = std::move(tasks.front());
                            tasks.pop_front();
                        }

                        task();

                        {
                            std::lock_guard<std::mutex> lock(poolMutex);
                            --inFlight;
                        }
                        workAvailable.notify_all();
                    }
                });
            }
        }

        ~ClientThreadPool()
        {
            {
                std::lock_guard<std::mutex> lock(poolMutex);
                stopping = true;
            }
            workAvailable.notify_all();
            for (std::thread& worker : workers)
            {
                if (worker.joinable())
                {
                    worker.join();
                }
            }
        }

        bool submit(std::function<void()> task)
        {
            // inFlight includes running and queued jobs, so accepted clients
            // never exceed the fixed pool capacity.
            std::lock_guard<std::mutex> lock(poolMutex);
            if (stopping || inFlight >= workers.size())
            {
                return false;
            }
            ++inFlight;
            tasks.push_back(std::move(task));
            workAvailable.notify_one();
            return true;
        }

    private:
        std::mutex poolMutex;
        std::condition_variable workAvailable;
        std::deque<std::function<void()>> tasks;
        std::vector<std::thread> workers;
        size_t inFlight;
        bool stopping;
    };

    void handleClient(sock_t clientSocket)
    {
        setReceiveTimeout(clientSocket, 10);

        std::string receivedData;
        std::string connectedCity = "unknown";
        std::string connectionSource = "Simulated";
        bool sourceDeclared = false;
        char receiveBuffer[512];
        int receivedBytes;
        std::vector<Reading> snapshot;
        bool snapshotReady = false;

        while ((receivedBytes = recv(clientSocket, receiveBuffer,
                                     sizeof receiveBuffer, 0)) > 0)
        {
            receivedData.append(receiveBuffer, receivedBytes);
            snapshotReady = false;

            size_t lineEnd;
            while ((lineEnd = receivedData.find('\n')) != std::string::npos)
            {
                std::string line = receivedData.substr(0, lineEnd);
                receivedData.erase(0, lineEnd + 1);

                if (line.compare(0, 7, "SOURCE=") == 0)
                {
                    if (connectedCity != "unknown" || sourceDeclared
                        || (line != "SOURCE=Live"
                            && line != "SOURCE=Simulated"))
                    {
                        const char rejection[] =
                            "ERROR: source declaration must be SOURCE=Live or "
                            "SOURCE=Simulated and appear once before readings\n";
                        send(clientSocket, rejection,
                             static_cast<int>(sizeof rejection - 1),
                             SEND_FLAGS);
                        closeSocket(clientSocket);
                        std::lock_guard<std::mutex> lock(outputMutex);
                        std::cout << "CONNECTION REJECTED: invalid source "
                                     "declaration\n";
                        return;
                    }
                    connectionSource = line.substr(7);
                    sourceDeclared = true;
                    continue;
                }

                Reading reading;

                std::lock_guard<std::mutex> lock(outputMutex);
                if (!parseReading(line, reading))
                {
                    std::cout << "REJECTED (" << ++rejectedCount
                              << "): " << line << std::endl;
                    continue;
                }

                if (connectedCity == "unknown")
                {
                    if (cityConnectionCount[reading.city] > 0
                        && cityConnectionSource[reading.city]
                               != connectionSource)
                    {
                        const char rejection[] =
                            "ERROR: city already has a "
                            "different data source connected\n";
                        send(clientSocket, rejection,
                             static_cast<int>(sizeof rejection - 1),
                             SEND_FLAGS);
                        closeSocket(clientSocket);
                        std::cout << "CONNECTION REJECTED: " << CITIES[reading.city]
                                  << " already uses "
                                  << cityConnectionSource[reading.city]
                                  << " data\n";
                        return;
                    }
                    connectedCity = CITIES[reading.city];
                    ++cityConnectionCount[reading.city];
                    cityConnected[reading.city] = true;
                    cityConnectionSource[reading.city] = connectionSource;
                    std::cout << "[" << connectedCity << "] CONNECTED" << std::endl;
                }

                weatherCsv << line << '\n';
                weatherCsv.flush();
                ++storedCount;
                addRecentReading(reading);
                latestReadings[reading.city] = reading;
                hasLatestReading[reading.city] = true;
                liveLatestReadings[reading.city] = reading;
                hasLiveLatestReading[reading.city] = true;
                latestSource[reading.city] =
                    connectionSource == "Live" ? "Live" : "Simulated";
                latestTimestamp[reading.city] = timestampFromLine(line);
                std::cout << "[" << connectedCity
                          << "] temp=" << reading.temp
                          << " rain=" << reading.rain
                          << " wind=" << reading.wind
                          << " vis=" << reading.visibility;
                printAlerts(reading);

                if (storedCount % 100 == 0)
                {
                    snapshot = recentReadings;
                    snapshotReady = true;
                }
            }

            // Shared parallel processing runs after the mutex is released.
            if (snapshotReady)
            {
                Result computedStats = processInParallel(snapshot, 4);
                std::lock_guard<std::mutex> lock(outputMutex);
                parallelStats = computedStats;
                snapshotReady = false;
            }

            if (receivedData.size() > 4096)
            {
                receivedData.clear();
            }
        }

        closeSocket(clientSocket);
        std::lock_guard<std::mutex> lock(outputMutex);
        if (connectedCity != "unknown")
        {
            for (int cityIndex = 0; cityIndex < CITY_COUNT; ++cityIndex)
            {
                if (connectedCity == CITIES[cityIndex])
                {
                    if (cityConnectionCount[cityIndex] > 0)
                    {
                        --cityConnectionCount[cityIndex];
                    }
                    cityConnected[cityIndex] =
                        cityConnectionCount[cityIndex] > 0;
                    if (!cityConnected[cityIndex])
                    {
                        cityConnectionSource[cityIndex].clear();
                    }
                    break;
                }
            }
        }
        std::cout << "[" << connectedCity << "] DISCONNECTED (stored="
                  << storedCount << ")\n";
    }
}

int main()
{
    initNetwork();
    weatherCsv.open("weather_data.csv", std::ios::app);
    if (!weatherCsv)
    {
        std::cerr << "Could not open weather_data.csv\n";
        return 1;
    }

    httplib::Server httpServer;

    httpServer.Get("/latest", [](const httplib::Request&, httplib::Response& response)
    {
        std::lock_guard<std::mutex> lock(outputMutex);
        std::ostringstream json;
        json << "{\"cities\":[";
        for (int cityIndex = 0; cityIndex < CITY_COUNT; ++cityIndex)
        {
            if (cityIndex > 0)
            {
                json << ',';
            }
            json << "{\"city\":\"" << CITIES[cityIndex] << "\"";
            if (hasLatestReading[cityIndex])
            {
                const Reading& reading = latestReadings[cityIndex];
                json << ",\"temp\":" << reading.temp
                     << ",\"humidity\":" << reading.humidity
                     << ",\"rain\":" << reading.rain
                     << ",\"wind\":" << reading.wind
                     << ",\"visibility\":" << reading.visibility
                     << ",\"risk\":\"" << getRiskName(reading) << "\""
                     << ",\"advice\":\"" << getWeatherAdvice(reading) << "\""
                     << ",\"source\":\"" << latestSource[cityIndex] << "\""
                     << ",\"timestamp\":\""
                     << jsonEscape(latestTimestamp[cityIndex]) << "\"";
            }
            json << '}';
        }
        json << "]}";
        response.set_content(json.str(), "application/json");
    });

    httpServer.Post("/reading",
        [](const httplib::Request& request, httplib::Response& response)
    {
        if (API_TOKEN.empty())
        {
            response.status = 503;
            response.set_content(
                "{\"error\":\"WEATHER_API_TOKEN environment variable is not configured\"}",
                "application/json");
            return;
        }

        const std::string authorization =
            request.has_header("Authorization")
                ? request.get_header_value("Authorization")
                : std::string();
        const std::string bearerPrefix = "Bearer ";
        if (authorization.compare(0, bearerPrefix.size(), bearerPrefix) != 0
            || authorization.substr(bearerPrefix.size()) != API_TOKEN)
        {
            response.status = 401;
            response.set_content(
                "{\"error\":\"Unauthorized: valid Bearer token required\"}",
                "application/json");
            return;
        }

        if (!request.has_param("city")
            || !request.has_param("temp")
            || !request.has_param("humidity")
            || !request.has_param("rain")
            || !request.has_param("wind")
            || !request.has_param("visibility"))
        {
            response.status = 400;
            response.set_content("{\"error\":\"Missing reading fields\"}",
                                 "application/json");
            return;
        }

        const std::string city = request.get_param_value("city");
        Reading reading{};
        reading.city = -1;
        for (int cityIndex = 0; cityIndex < CITY_COUNT; ++cityIndex)
        {
            if (city == CITIES[cityIndex])
            {
                reading.city = cityIndex;
                break;
            }
        }

        try
        {
            reading.temp = std::stod(request.get_param_value("temp"));
            reading.humidity = std::stod(request.get_param_value("humidity"));
            reading.rain = std::stod(request.get_param_value("rain"));
            reading.wind = std::stod(request.get_param_value("wind"));
            reading.visibility = std::stod(request.get_param_value("visibility"));
        }
        catch (const std::exception&)
        {
            response.status = 400;
            response.set_content("{\"error\":\"Reading values must be numbers\"}",
                                 "application/json");
            return;
        }

        char timestamp[32];
        std::time_t now = std::time(nullptr);
        std::strftime(timestamp, sizeof timestamp,
                      "%Y-%m-%d %H:%M:%S",
                      std::localtime(&now));

        std::string line = city + "," + timestamp
            + "," + request.get_param_value("temp")
            + "," + request.get_param_value("humidity")
            + "," + request.get_param_value("rain")
            + "," + request.get_param_value("wind")
            + "," + request.get_param_value("visibility");

        std::vector<Reading> snapshot;
        bool snapshotReady = false;
        {
            std::lock_guard<std::mutex> lock(outputMutex);
            if (reading.city < 0
                || !parseReading(line, reading)
                || reading.city < 0)
            {
                response.status = 400;
                response.set_content("{\"error\":\"Invalid city or reading range\"}",
                                     "application/json");
                return;
            }

            weatherCsv << line << '\n';
            weatherCsv.flush();
            ++storedCount;
            latestReadings[reading.city] = reading;
            hasLatestReading[reading.city] = true;
            latestSource[reading.city] = "Manual";
            latestTimestamp[reading.city] = timestamp;
            addRecentReading(reading);
            if (storedCount % 100 == 0)
            {
                snapshot = recentReadings;
                snapshotReady = true;
            }
        }

        if (snapshotReady)
        {
            Result computedStats = processInParallel(snapshot, 4);
            std::lock_guard<std::mutex> lock(outputMutex);
            parallelStats = computedStats;
        }

        response.set_content("{\"success\":true}",
                             "application/json");
    });

    httpServer.Get("/status", [](const httplib::Request&, httplib::Response& response)
    {
        std::lock_guard<std::mutex> lock(outputMutex);
        std::ostringstream json;
        json << "{\"cities\":[";
        for (int cityIndex = 0; cityIndex < CITY_COUNT; ++cityIndex)
        {
            if (cityIndex > 0)
            {
                json << ',';
            }
            json << "{\"city\":\"" << CITIES[cityIndex] << "\""
                 << ",\"connected\":"
                 << (cityConnected[cityIndex] ? "true" : "false")
                 << ",\"source\":\""
                 << latestSource[cityIndex]
                 << "\""
                 << '}';
        }
        json << "]}";
        response.set_content(json.str(), "application/json");
    });

    httpServer.Get("/alerts", [](const httplib::Request&, httplib::Response& response)
    {
        std::lock_guard<std::mutex> lock(outputMutex);
        std::ostringstream json;
        json << "{\"cities\":[";
        for (int cityIndex = 0; cityIndex < CITY_COUNT; ++cityIndex)
        {
            if (cityIndex > 0)
            {
                json << ',';
            }
            json << "{\"city\":\"" << CITIES[cityIndex] << "\"";
            if (hasLatestReading[cityIndex])
            {
                const AlertFlags alerts = getAlerts(latestReadings[cityIndex]);
                json << ",\"risk\":\"" << getRiskName(latestReadings[cityIndex]) << "\""
                     << ",\"advice\":\"" << getWeatherAdvice(latestReadings[cityIndex]) << "\"";
                json << ",\"alerts\":[";
                bool first = true;
                auto addAlert = [&json, &first](const char* name)
                {
                    if (!first)
                    {
                        json << ',';
                    }
                    first = false;
                    json << "\"" << name << "\"";
                };
                if (alerts.heat) addAlert("Heat");
                if (alerts.cold) addAlert("Cold");
                if (alerts.heavyRain) addAlert("Heavy rain");
                if (alerts.highWind) addAlert("High wind");
                if (alerts.highHumidity) addAlert("High humidity");
                if (alerts.fog) addAlert("Fog");
                json << ']';
            }
            else
            {
                json << ",\"risk\":\"Unknown\",\"advice\":\"Connect a client to receive local conditions.\",\"alerts\":[]";
            }
            json << '}';
        }
        json << "]}";
        response.set_content(json.str(), "application/json");
    });

    httpServer.Get("/stats", [](const httplib::Request&, httplib::Response& response)
    {
        std::lock_guard<std::mutex> lock(outputMutex);
        std::ostringstream json;
        json << "{\"cities\":[";
        for (int cityIndex = 0; cityIndex < CITY_COUNT; ++cityIndex)
        {
            if (cityIndex > 0)
            {
                json << ',';
            }
            const Stats& stats = parallelStats.cities[cityIndex];
            json << "{\"city\":\"" << CITIES[cityIndex] << "\""
                 << ",\"count\":" << stats.count;
            if (stats.count > 0)
            {
                json << ",\"average\":" << stats.temperatureSum / stats.count
                     << ",\"min\":" << stats.minimumTemperature
                     << ",\"max\":" << stats.maximumTemperature
                     << ",\"temperature_stddev\":" << std::sqrt(
                         stats.temperatureM2 / stats.count)
                     << ",\"heat_index\":" << stats.heatIndexSum / stats.count;
            }
            else
            {
                json << ",\"average\":null"
                     << ",\"min\":null"
                     << ",\"max\":null"
                     << ",\"temperature_stddev\":null"
                     << ",\"heat_index\":null";
            }
            json << ",\"rain_total\":" << stats.rainSum
                 << ",\"alerts\":" << stats.alertCount
                 << '}';
        }
        json << "]}";
        response.set_content(json.str(), "application/json");
    });

    httpServer.Get("/routes", [](const httplib::Request&, httplib::Response& response)
    {
        std::lock_guard<std::mutex> lock(outputMutex);
        RouteStatus routeStatus[CITY_COUNT];

        for (int cityIndex = 0; cityIndex < CITY_COUNT; ++cityIndex)
        {
            if (!cityConnected[cityIndex] || !hasLiveLatestReading[cityIndex])
            {
                routeStatus[cityIndex] = RouteStatus::Unknown;
            }
            else
            {
                routeStatus[cityIndex] =
                    getRouteStatus(liveLatestReadings[cityIndex]);
            }
        }

        RouteStatus lahoreIslamabad =
            !cityConnected[0] || !cityConnected[2]
                ? RouteStatus::Unknown
                : worseRouteStatus(routeStatus[0], routeStatus[2]);
        RouteStatus lahoreKarachi =
            !cityConnected[0] || !cityConnected[1]
                ? RouteStatus::Unknown
                : worseRouteStatus(routeStatus[0], routeStatus[1]);

        std::ostringstream json;
        json << "{\"routes\":["
             << "{\"name\":\"Lahore-Islamabad\",\"status\":\""
             << routeStatusName(lahoreIslamabad) << "\"}"
             << ",{\"name\":\"Lahore-Karachi\",\"status\":\""
             << routeStatusName(lahoreKarachi) << "\"}"
             << "]}";
        response.set_content(json.str(), "application/json");
    });

    httpServer.Get("/benchmark", [](const httplib::Request&, httplib::Response& response)
    {
        std::vector<Reading> readings;
        double loadMilliseconds = 0.0;
        const char* sourceFile = "dataset.csv";
        std::ifstream input(sourceFile);
        if (!input)
        {
            response.status = 404;
            response.set_content(
                "{\"source_file\":\"dataset.csv\","
                "\"error\":\"Missing benchmark dataset: dataset.csv\"}",
                "application/json");
            return;
        }

        readings.clear();
        std::string line;
        Reading reading;
        loadMilliseconds = measureMilliseconds([&]
        {
            while (std::getline(input, line))
            {
                if (!line.empty() && line.back() == '\r')
                {
                    line.pop_back();
                }
                if (parseReading(line, reading))
                {
                    readings.push_back(reading);
                }
            }
        });

        if (readings.empty())
        {
            response.set_content(
                "{\"source_file\":\"dataset.csv\",\"record_count\":0,"
                "\"load_ms\":0.0,"
                "\"serial_ms\":null,\"warmup_runs\":1,"
                "\"timed_runs\":10,\"threads\":[]}",
                "application/json");
            return;
        }

        Result baseResult;
        processRange(readings, 0, readings.size(), baseResult);
        double serialMilliseconds = 0.0;
        constexpr int timedRunCount = 10;
        for (int run = 0; run < timedRunCount; ++run)
        {
            serialMilliseconds += measureMilliseconds([&]
            {
                processRange(readings, 0, readings.size(), baseResult);
            });
        }
        serialMilliseconds /= timedRunCount;

        std::ostringstream json;
        json << "{\"source_file\":\"dataset.csv\",\"record_count\":" << readings.size()
             << ",\"load_ms\":" << loadMilliseconds
             << ",\"serial_ms\":" << serialMilliseconds
             << ",\"warmup_runs\":1"
             << ",\"timed_runs\":" << timedRunCount
             << ",\"threads\":[";

        for (int threadIndex = 0; threadIndex < 4; ++threadIndex)
        {
            const int threadCount = 1 << threadIndex;
            Result parallelResult;
            parallelResult = processInParallel(readings, threadCount);

            double parallelMilliseconds = 0.0;
            for (int run = 0; run < timedRunCount; ++run)
            {
                parallelMilliseconds += measureMilliseconds([&]
                {
                    parallelResult =
                        processInParallel(readings, threadCount);
                });
            }
            parallelMilliseconds /= timedRunCount;

            const double speedup =
                serialMilliseconds / parallelMilliseconds;
            const double efficiency =
                speedup / static_cast<double>(threadCount);

            if (threadIndex > 0)
            {
                json << ',';
            }
            json << "{\"threads\":" << threadCount
                 << ",\"ms\":" << parallelMilliseconds
                 << ",\"speedup\":" << speedup
                 << ",\"efficiency\":" << efficiency
                 << ",\"match\":"
                 << (resultsMatch(baseResult, parallelResult)
                         ? "true" : "false")
                 << '}';
        }
        json << "]}";
        response.set_content(json.str(), "application/json");
    });

    httpServer.set_mount_point("/", "./dashboard");

    std::thread httpThread([&httpServer]
    {
        std::cout << "HTTP server listening on port " << HTTP_PORT << '\n';
        // Simple server thread: HTTP requests can run beside TCP clients.
        httpServer.listen("0.0.0.0", HTTP_PORT);
    });
    httpThread.detach();

    sock_t serverSocket = socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = INADDR_ANY;
    address.sin_port = htons(SERVER_PORT);

    if (bind(serverSocket, reinterpret_cast<sockaddr*>(&address),
             sizeof address) != 0
        || listen(serverSocket, 10) != 0)
    {
        std::cerr << "Port " << SERVER_PORT << " is already busy\n";
        closeSocket(serverSocket);
        return 1;
    }

    constexpr size_t CLIENT_POOL_SIZE = 4;
    ClientThreadPool clientPool(CLIENT_POOL_SIZE);
    std::cout << "Server listening on port " << SERVER_PORT << '\n';
    while (true)
    {
        sock_t clientSocket = accept(serverSocket, nullptr, nullptr);
        if (clientSocket != INVALID_SOCKET)
        {
            const bool accepted =
                clientPool.submit([clientSocket]
                {
                    handleClient(clientSocket);
                });
            if (!accepted)
            {
                const char rejectMessage[] =
                    "ERROR: connection limit reached (4 clients)\n";
                send(clientSocket, rejectMessage,
                     static_cast<int>(sizeof rejectMessage - 1),
                     SEND_FLAGS);
                closeSocket(clientSocket);
                std::lock_guard<std::mutex> lock(outputMutex);
                std::cout << "CONNECTION REJECTED: client limit of "
                          << CLIENT_POOL_SIZE << " reached\n";
            }
        }
    }
}
