#pragma once

#include "common.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <thread>
#include <vector>

struct Stats
{
    long count = 0;
    long alertCount = 0;
    double temperatureSum = 0;
    double rainSum = 0;
    double heatIndexSum = 0;
    double temperatureMean = 0;
    double temperatureM2 = 0;
    double maximumTemperature = -1e9;
    double minimumTemperature = 1e9;
};

struct Result
{
    Stats cities[CITY_COUNT];
};

// Each thread processes one range and writes only to its local Result.
inline void processRange(const std::vector<Reading>& readings,
                         size_t first,
                         size_t last,
                         Result& output)
{
    Result localResult;

    for (size_t index = first; index < last; ++index)
    {
        const Reading& reading = readings[index];
        Stats& stats = localResult.cities[reading.city];

        ++stats.count;
        stats.temperatureSum += reading.temp;
        stats.rainSum += reading.rain;
        stats.heatIndexSum += getHeatIndex(reading);
        const double delta = reading.temp - stats.temperatureMean;
        stats.temperatureMean +=
            delta / static_cast<double>(stats.count);
        stats.temperatureM2 +=
            delta * (reading.temp - stats.temperatureMean);
        stats.maximumTemperature =
            std::max(stats.maximumTemperature, reading.temp);
        stats.minimumTemperature =
            std::min(stats.minimumTemperature, reading.temp);
        stats.alertCount += getAlertCount(getAlerts(reading));
    }

    output = localResult;
}

// Creates one thread per range, then joins and combines partial results.
inline Result processInParallel(const std::vector<Reading>& readings,
                                int threadCount)
{
    if (threadCount < 1)
    {
        threadCount = 1;
    }

    std::vector<Result> partialResults(threadCount);
    std::vector<std::thread> threads;

    for (int threadIndex = 0; threadIndex < threadCount; ++threadIndex)
    {
        const size_t first =
            readings.size() * threadIndex / threadCount;
        const size_t last =
            readings.size() * (threadIndex + 1) / threadCount;

        threads.emplace_back(processRange,
                             std::cref(readings),
                             first,
                             last,
                             std::ref(partialResults[threadIndex]));
    }

    for (std::thread& thread : threads)
    {
        thread.join();
    }

    Result total;
    for (const Result& partial : partialResults)
    {
        for (int cityIndex = 0; cityIndex < CITY_COUNT; ++cityIndex)
        {
            Stats& destination = total.cities[cityIndex];
            const Stats& source = partial.cities[cityIndex];
            const double destinationCount =
                static_cast<double>(destination.count);

            destination.count += source.count;
            destination.alertCount += source.alertCount;
            destination.temperatureSum += source.temperatureSum;
            destination.rainSum += source.rainSum;
            destination.heatIndexSum += source.heatIndexSum;
            destination.maximumTemperature =
                std::max(destination.maximumTemperature,
                         source.maximumTemperature);
            destination.minimumTemperature =
                std::min(destination.minimumTemperature,
                         source.minimumTemperature);

            if (source.count > 0)
            {
                if (destinationCount == 0)
                {
                    destination.temperatureMean =
                        source.temperatureMean;
                    destination.temperatureM2 =
                        source.temperatureM2;
                }
                else
                {
                    const double sourceCount =
                        static_cast<double>(source.count);
                    const double combinedMean =
                        destination.temperatureMean;
                    const double sourceMean =
                        source.temperatureMean;
                    const double newCount =
                        destinationCount + sourceCount;
                    const double delta =
                        sourceMean - combinedMean;

                    destination.temperatureM2 +=
                        source.temperatureM2
                        + delta * delta
                        * destinationCount * sourceCount / newCount;
                    destination.temperatureMean =
                        (combinedMean * destinationCount
                         + sourceMean * sourceCount) / newCount;
                }
            }
        }
    }
    return total;
}

inline bool resultsMatch(const Result& first, const Result& second)
{
    for (int cityIndex = 0; cityIndex < CITY_COUNT; ++cityIndex)
    {
        const Stats& a = first.cities[cityIndex];
        const Stats& b = second.cities[cityIndex];

        if (a.count != b.count
            || a.alertCount != b.alertCount
            || a.maximumTemperature != b.maximumTemperature
            || a.minimumTemperature != b.minimumTemperature)
        {
            return false;
        }
        if (std::fabs(a.temperatureSum - b.temperatureSum) > 1e-4
            || std::fabs(a.rainSum - b.rainSum) > 1e-4)
        {
            return false;
        }
        if (std::fabs(a.heatIndexSum - b.heatIndexSum) > 1e-4
            || std::fabs(a.temperatureM2 - b.temperatureM2) > 1e-4)
        {
            return false;
        }
    }
    return true;
}

template<class Function>
double measureMilliseconds(Function function)
{
    const auto start = std::chrono::steady_clock::now();
    function();
    const auto finish = std::chrono::steady_clock::now();
    return std::chrono::duration<double, std::milli>(
        finish - start).count();
}
