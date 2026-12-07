// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
//

#ifndef LOG_RING_H
#define LOG_RING_H

#include <cstddef>
#include <ctime>
#include <mutex>
#include <string>
#include <vector>

#include "logging.h"

// One retained log line. Kept as plain data so consumers (the stats screen,
// tests) never have to link against notcurses to read it.
struct LogRecord {
  LogLevel level = LEVEL_DEBUG;
  std::string category;
  std::string message;
  std::time_t time = 0;
};

// A fixed-capacity, thread-safe ring of recent log records.
//
// Insertion order is always preserved: when the ring is full the oldest
// record is overwritten. Reads are snapshots, so a consumer holding a tail()
// result is never invalidated by a concurrent push().
//
// This class must never call log_write(). It is itself a log sink, and doing
// so would recurse through log_write() forever.
class LogRing {
 public:
  static constexpr std::size_t kDefaultCapacity = 512;

  explicit LogRing(std::size_t capacity = kDefaultCapacity);

  // Store one record. Returns false when the ring is disabled (capacity 0) or
  // already full of nothing meaningful. Never blocks.
  bool push(LogLevel level, const char *category, const std::string &message);

  // The most recent records in insertion order (oldest first), at most n.
  // Asking for more than the ring holds simply returns everything it has.
  std::vector<LogRecord> tail(std::size_t n) const;

  // Drop every record but keep the capacity.
  void clear();

  std::size_t size() const;
  std::size_t capacity() const;

 private:
  std::vector<LogRecord> records_;
  std::size_t head_ = 0;  // write cursor: position of the next record
  std::size_t count_ = 0; // number of valid records currently stored
  mutable std::mutex mutex_;
};

// The process-wide ring. log_write() feeds it; the stats screen reads it.
LogRing &log_ring();

#endif // LOG_RING_H