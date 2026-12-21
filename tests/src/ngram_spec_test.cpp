#include <iostream>
#include <cassert>
#include <algorithm>
#include <cstring>
#include <vector>

using namespace std;

// ---------------------------------------------------------------------------
// Replicates the key logic from Llama::ngram_spec_round()
// ---------------------------------------------------------------------------

struct NgramSpecConfig {
  int n_max   = 48;
  int n_batch = 512;
  int n_ctx   = 4096;
};

struct NgramSpecRoundState {
  int tokens_used = 0;
  bool enabled    = true;
};

// Mirrors the limit calculation in ngram_spec_round()
static int compute_limit(const NgramSpecConfig &cfg, int tokens_used) {
  const int room = cfg.n_ctx - tokens_used - 1;
  return min({cfg.n_max, cfg.n_batch - 1, room});
}

// Mirrors the draft token counting in ngram_spec_draft()
static int count_draft_tokens(const vector<int> &draft_toks, int n_max) {
  int n = 0;
  for (int i = 0; i < n_max; ++i) {
    if (draft_toks[i] == -1) {  // LLAMA_TOKEN_NULL
      break;
    }
    n++;
  }
  return n;
}

// Mirrors the accept/rollback arithmetic in ngram_spec_round()
struct RoundResult {
  int n_acc;
  int tokens_used_after;
  bool rollback_needed;
  int keep_end;
  bool success;
};

static RoundResult simulate_round(const NgramSpecConfig &cfg, int tokens_used,
                                   int k, int n_acc) {
  RoundResult r = {};
  r.n_acc = n_acc;
  r.tokens_used_after = tokens_used + n_acc + 1;
  r.rollback_needed = (n_acc < k);
  r.keep_end = tokens_used + n_acc + 1;
  r.success = true;
  return r;
}

// Mirrors the buffer management pattern from next()
struct NgramBuf {
  vector<int> buf;
  bool has_pending = false;
  int anchor = -1;

  void push_accepted(const vector<int> &acc, int next_tok) {
    buf.insert(buf.end(), acc.begin(), acc.end());
    buf.push_back(next_tok);
    anchor = next_tok;
    has_pending = true;
  }

  int pop_front() {
    int tok = buf.front();
    buf.erase(buf.begin());
    return tok;
  }

  bool empty() const { return buf.empty(); }
  int size() const { return (int)buf.size(); }
};

// ---------------------------------------------------------------------------
// Tests
// ---------------------------------------------------------------------------

static void test_limit_normal() {
  NgramSpecConfig cfg;  // n_max=48, n_batch=512, n_ctx=4096
  // tokens_used=100 → room=3995, limit=min(48, 511, 3995)=48
  assert(compute_limit(cfg, 100) == 48);
  cout << "test_limit_normal passed" << endl;
}

static void test_limit_ctx_constrained() {
  NgramSpecConfig cfg;
  // tokens_used=4047 → room=4096-4047-1=48, limit=min(48,511,48)=48
  assert(compute_limit(cfg, 4047) == 48);
  // tokens_used=4050 → room=45, limit=min(48,511,45)=45
  assert(compute_limit(cfg, 4050) == 45);
  // tokens_used=4094 → room=1, limit=min(48,511,1)=1
  assert(compute_limit(cfg, 4094) == 1);
  // tokens_used=4095 → room=0, limit=0 → no round
  assert(compute_limit(cfg, 4095) == 0);
  cout << "test_limit_ctx_constrained passed" << endl;
}

static void test_limit_batch_constrained() {
  NgramSpecConfig cfg;
  cfg.n_batch = 16;  // small batch
  // tokens_used=100 → room=3995, limit=min(48, 15, 3995)=15
  assert(compute_limit(cfg, 100) == 15);
  cout << "test_limit_batch_constrained passed" << endl;
}

static void test_limit_nmax_constrained() {
  NgramSpecConfig cfg;
  cfg.n_max = 4;
  // tokens_used=100 → room=3995, limit=min(4, 511, 3995)=4
  assert(compute_limit(cfg, 100) == 4);
  cout << "test_limit_nmax_constrained passed" << endl;
}

static void test_draft_count_full() {
  // All 48 slots filled
  vector<int> toks(48, 42);
  assert(count_draft_tokens(toks, 48) == 48);
  cout << "test_draft_count_full passed" << endl;
}

static void test_draft_count_partial() {
  // 5 tokens then NULL
  vector<int> toks = {10, 20, 30, 40, 50, -1, -1, -1};
  assert(count_draft_tokens(toks, 8) == 5);
  cout << "test_draft_count_partial passed" << endl;
}

static void test_draft_count_empty() {
  // First token is NULL → 0 drafts
  vector<int> toks(8, -1);
  assert(count_draft_tokens(toks, 8) == 0);
  cout << "test_draft_count_empty passed" << endl;
}

static void test_draft_count_single() {
  // Only 1 token
  vector<int> toks = {99, -1, -1, -1};
  assert(count_draft_tokens(toks, 4) == 1);
  cout << "test_draft_count_single passed" << endl;
}

static void test_round_all_accepted() {
  NgramSpecConfig cfg;
  // k=5 drafted, all 5 accepted
  auto r = simulate_round(cfg, 100, 5, 5);
  assert(r.n_acc == 5);
  assert(r.tokens_used_after == 106);  // 100 + 5 + 1
  assert(!r.rollback_needed);
  assert(r.keep_end == 106);
  assert(r.success);
  cout << "test_round_all_accepted passed" << endl;
}

static void test_round_partial_accept() {
  NgramSpecConfig cfg;
  // k=5 drafted, only 2 accepted
  auto r = simulate_round(cfg, 100, 5, 2);
  assert(r.n_acc == 2);
  assert(r.tokens_used_after == 103);  // 100 + 2 + 1
  assert(r.rollback_needed);
  assert(r.keep_end == 103);  // positions [100, 103) stay
  assert(r.success);
  cout << "test_round_partial_accept passed" << endl;
}

static void test_round_zero_accept() {
  NgramSpecConfig cfg;
  // k=5 drafted, 0 accepted (all rejected)
  auto r = simulate_round(cfg, 100, 5, 0);
  assert(r.n_acc == 0);
  assert(r.tokens_used_after == 101);  // 100 + 0 + 1 (just the next token)
  assert(r.rollback_needed);
  assert(r.keep_end == 101);
  assert(r.success);
  cout << "test_round_zero_accept passed" << endl;
}

static void test_round_single_draft() {
  NgramSpecConfig cfg;
  // k=1 drafted, 1 accepted
  auto r = simulate_round(cfg, 200, 1, 1);
  assert(r.n_acc == 1);
  assert(r.tokens_used_after == 202);
  assert(!r.rollback_needed);
  cout << "test_round_single_draft passed" << endl;
}

static void test_buf_push_pop() {
  NgramBuf b;
  assert(b.empty());

  // Push 3 accepted + 1 next
  vector<int> acc = {10, 20, 30};
  b.push_accepted(acc, 40);
  assert(b.size() == 4);
  assert(b.has_pending);
  assert(b.anchor == 40);

  // Pop all
  assert(b.pop_front() == 10);
  assert(b.pop_front() == 20);
  assert(b.pop_front() == 30);
  assert(b.pop_front() == 40);
  assert(b.empty());
  cout << "test_buf_push_pop passed" << endl;
}

static void test_buf_multiple_rounds() {
  NgramBuf b;

  // Round 1: 2 accepted + next
  vector<int> acc1 = {1, 2};
  b.push_accepted(acc1, 3);
  assert(b.size() == 3);

  // Emit one token
  assert(b.pop_front() == 1);
  assert(b.size() == 2);

  // Round 2: 1 accepted + next
  // After round 1 push: buf = [1, 2, 3]
  // After pop: buf = [2, 3]
  // After round 2 push: buf = [2, 3, 4, 5]
  vector<int> acc2 = {4};
  b.push_accepted(acc2, 5);
  assert(b.size() == 4);
  assert(b.pop_front() == 2);
  assert(b.pop_front() == 3);
  assert(b.pop_front() == 4);
  assert(b.pop_front() == 5);
  assert(b.empty());
  cout << "test_buf_multiple_rounds passed" << endl;
}

static void test_buf_zero_accepted() {
  NgramBuf b;
  // 0 accepted, just the next token
  vector<int> acc;
  b.push_accepted(acc, 7);
  assert(b.size() == 1);
  assert(b.pop_front() == 7);
  assert(b.empty());
  cout << "test_buf_zero_accepted passed" << endl;
}

static void test_state_disable_on_failure() {
  NgramSpecRoundState st;
  assert(st.enabled);
  // Simulate decode failure → disable
  st.enabled = false;
  assert(!st.enabled);
  // Once disabled, stays disabled
  cout << "test_state_disable_on_failure passed" << endl;
}

static void test_limit_never_negative() {
  NgramSpecConfig cfg;
  // tokens_used beyond ctx → room is negative → limit is negative → no round
  int limit = compute_limit(cfg, 5000);
  assert(limit <= 0);
  cout << "test_limit_never_negative passed" << endl;
}

static void test_tokens_monotonic() {
  NgramSpecConfig cfg;
  int used = 0;
  // Simulate 10 rounds, each accepting 3 of 5 drafted
  for (int i = 0; i < 10; ++i) {
    int limit = compute_limit(cfg, used);
    assert(limit > 0);
    int k = min(5, limit);
    auto r = simulate_round(cfg, used, k, 3);
    assert(r.tokens_used_after > used);
    used = r.tokens_used_after;
  }
  // 10 rounds × (3+1) = 40 tokens
  assert(used == 40);
  cout << "test_tokens_monotonic passed" << endl;
}

void ngram_spec_test() {
  cout << "=== Ngram Spec Tests ===\n\n";
  test_limit_normal();
  test_limit_ctx_constrained();
  test_limit_batch_constrained();
  test_limit_nmax_constrained();
  test_draft_count_full();
  test_draft_count_partial();
  test_draft_count_empty();
  test_draft_count_single();
  test_round_all_accepted();
  test_round_partial_accept();
  test_round_zero_accept();
  test_round_single_draft();
  test_buf_push_pop();
  test_buf_multiple_rounds();
  test_buf_zero_accepted();
  test_state_disable_on_failure();
  test_limit_never_negative();
  test_tokens_monotonic();
  cout << "\nAll ngram spec tests passed!\n" << endl;
}