// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#pragma once
#include "BenchmarkTypes.h"
#include <string>
#include <vector>

namespace RAMFlux::Benchmark {
namespace Analyzer {

double mean(const std::vector<double>& values);
double median(std::vector<double> values);
double stddev(const std::vector<double>& values, double mean);
double percentile(std::vector<double> values, double p);

PhaseStats calculateStats(const std::vector<BenchmarkSample>& samples);

// Computes phase stats, percentages, absolute deltas and efficiency score from
// raw samples. Leaves report metadata (appVersion, timestamp, config) untouched.
void computeReport(BenchmarkReport& report, const std::vector<BenchmarkSample>& samples);

// Strips path separators, drive colons and ".." sequences from a report prefix.
// Returns "benchmark" when nothing usable remains.
std::string sanitizeReportPrefix(const std::string& prefix);

} // namespace Analyzer
} // namespace RAMFlux::Benchmark
