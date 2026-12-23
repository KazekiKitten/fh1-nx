// D3dListCompiler::FindList with the "list that ran after this one" links (PrefetchNext): over random runs, repeated
// sequences and evictions it must give what `lists` holds, and never follow a link to an evicted list.
#include <cstdio>
#include <random>

#include "d3d_list_compiler.h"

using Compiler = rex::graphics::CommandProcessor::D3dListCompiler;

int main() {
  auto c = std::make_unique<Compiler>();
  std::vector<uint32_t> memory(1 << 16);  // "physical memory"
  std::mt19937 rng(1);
  std::vector<uint64_t> keys;
  for (uint32_t i = 0; i < 600; ++i) keys.push_back((uint64_t(i * 256 + 256) << 32) | (1 + rng() % 60));
  size_t next_hits = 0, evictions = 0;
  uint32_t pos = 0;
  for (uint32_t step = 0; step < 400000; ++step) {
    pos = rng() % 16 ? (pos + 1) % keys.size() : rng() % keys.size();  // mostly the same order, as the frames are
    const uint64_t key = keys[pos];
    next_hits += c->last_run && c->last_run_epoch == c->table_epoch && c->last_run->next &&
                 c->last_run->next_epoch == c->table_epoch && c->last_run->next->key == key;
    Compiler::List* const found = c->FindList(key);
    const auto it = c->lists.find(key);
    if (found != (it == c->lists.end() ? nullptr : &it->second)) {
      std::printf("FAIL: step %u, key %016llX\n", step, (unsigned long long)key);
      return 1;
    }
    Compiler::List& list = found ? *found : c->FindOrCreateList(key);
    if (list.key != key || &list != &c->lists.at(key)) {
      std::printf("FAIL: step %u, created key %016llX\n", step, (unsigned long long)key);
      return 1;
    }
    list.checks.resize(rng() % 3);
    c->PrefetchNext(list, step & 1, memory.data());
    if (rng() % 2000 == 0) {  // as D3dListExecute and the sweep evict
      for (auto e = c->lists.begin(); e != c->lists.end();) e = rng() % 4 ? std::next(e) : c->lists.erase(e);
      c->ClearFastCache();
      ++c->table_epoch;
      ++evictions;
    }
  }
  if (next_hits < 200000 || !evictions) {
    std::printf("FAIL: %zu link hits, %zu evictions\n", next_hits, evictions);
    return 1;
  }
  std::printf("d3d_list_next_test: PASS (%zu link hits, %zu evictions)\n", next_hits, evictions);
  return 0;
}
