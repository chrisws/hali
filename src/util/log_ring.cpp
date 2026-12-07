// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
//

#include "log_ring.h"

#include <algorithm>
#include <utility>

LogRing::LogRing(std::size_t capacity)
    : records_(capacity), head_(0), count_(0) {}

bool LogRing::push(LogLevel level, const char *category,
                   const std::string &message) {
  if (records_.empty()) {
    return false;
  }
  std::lock_guard<std::mutex> lock(mutex_);
  LogRecord rec;
  rec.level = level;
  rec.category = category ? category : "";
  rec.message = message;
  rec.time = std::time(nullptr);
  records_[head_] = std::move(rec);
  head_ = (head_ + 1) % records_.size();
  if (count_ < records_.size()) {
    ++count_;
  }
  return true;
}

std::vector<LogRecord> LogRing::tail(std::size_t n) const {
  std::lock_guard<std::mutex> lock(mutex_);
  std::size_t cap = records_.size();
  if (cap == 0 || count_ == 0) {
    return {};
  }
  std::size_t take = std::min(n, count_);
  // Oldest record sits at (head_ - count_) mod cap.
  std::size_t start = (head_ + cap - count_) % cap;
  std::vector<LogRecord> out;
  out.reserve(take);
  for (std::size_t i = 0; i < take; ++i) {
    out.push_back(records_[(start + i) % cap]);
  }
  return out;
}

void LogRing::clear() {
  std::lock_guard<std::mutex> lock(mutex_);
  head_ = 0;
  count_ = 0;
}

std::size_t LogRing::size() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return count_;
}

std::size_t LogRing::capacity() const {
  return records_.size();
}

LogRing &log_ring() {
  static LogRing ring(LogRing::kDefaultCapacity);
  return ring;
}