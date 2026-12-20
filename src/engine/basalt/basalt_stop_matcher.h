// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
//
// basalt_stop_matcher.h - Incremental stop-sequence matcher for Basalt engine
//
// Matches stop sequences over a byte buffer. Keeps a tail of
// max_stop_len-1 bytes, matches on flush, emits the prefix before the match.
#ifndef BASALT_STOP_MATCHER_H
#define BASALT_STOP_MATCHER_H

#include <string>
#include <vector>
#include <algorithm>

namespace hali {

//
// BasaltStopMatcher incrementally matches stop sequences over streamed text.
// Usage:
//   BasaltStopMatcher matcher;
//   matcher.add_stop("</s>");
//   matcher.add_stop("[END]");
//   matcher.reset();
//   for each chunk:
//     std::string emit;
//     bool stopped = matcher.feed(chunk, emit);
//     if (stopped) { /* emit contains text before stop */ break; }
//   // At end: matcher.flush(emit) to get any remaining buffered text.
//
class BasaltStopMatcher {
public:
  BasaltStopMatcher() = default;

  // Add a stop sequence. Empty sequences are ignored.
  void add_stop(const std::string &stop) {
    if (!stop.empty()) {
      stops_.push_back(stop);
      max_stop_len_ = std::max(max_stop_len_, stop.size());
    }
  }

  // Clear all stop sequences.
  void clear_stops() {
    stops_.clear();
    max_stop_len_ = 0;
  }

  // Reset the matcher state (call before starting a new generation).
  void reset() {
    buf_.clear();
    stopped_ = false;
    stop_pos_ = 0;
    base_ = 0;
  }

  // Check if a stop sequence was matched.
  bool stopped() const { return stopped_; }

  // Get the position in the original stream where the stop was found.
  // Only valid after stopped() returns true.
  size_t stop_position() const { return stop_pos_; }

  // Feed a chunk of text. Returns true if a stop sequence was matched.
  // On match, `emit` contains the text before the stop sequence.
  // On no match, `emit` contains the text that is safe to emit (excluding
  // the tail that might be part of a stop sequence).
  bool feed(const std::string &chunk, std::string &emit) {
    if (stopped_) {
      emit.clear();
      return true;
    }

    buf_ += chunk;

    // Check for stop sequences in the buffer.
    for (const auto &stop : stops_) {
      size_t pos = buf_.find(stop);
      if (pos != std::string::npos) {
        stopped_ = true;
        stop_pos_ = base_ + pos;
        emit = buf_.substr(0, pos);
        buf_.clear();
        return true;
      }
    }

    // No match: emit everything except the tail that might be part of a stop.
    size_t safe_len = buf_.size();
    if (max_stop_len_ > 1 && safe_len > max_stop_len_ - 1) {
      safe_len = safe_len - (max_stop_len_ - 1);
    }
    emit = buf_.substr(0, safe_len);
    buf_.erase(0, safe_len);
    base_ += safe_len;

    return false;
  }

  // Flush any remaining buffered text (call at end of generation).
  // Returns the remaining text. Does not check for stops.
  std::string flush() {
    std::string result = buf_;
    buf_.clear();
    return result;
  }

  // Get the maximum stop sequence length.
  size_t max_stop_len() const { return max_stop_len_; }

  // Check if any stop sequences are configured.
  bool has_stops() const { return !stops_.empty(); }

private:
  std::vector<std::string> stops_;
  std::string buf_;
  size_t max_stop_len_ = 0;
  size_t base_ = 0;  // absolute stream position of buf_[0]
  bool stopped_ = false;
  size_t stop_pos_ = 0;
};

}  // namespace hali

#endif  // BASALT_STOP_MATCHER_H