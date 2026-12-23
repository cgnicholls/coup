// Many searches at once: positions with the same tree share a batch, and batches are spread over all cores.
#pragma once
#include <atomic>
#include <thread>
#include "search.hpp"

namespace coup {

// Calls f(i, worker) for every i below n.
template <class F>
void parallel(size_t n, int workers, F f) {
  std::atomic<size_t> next{0};
  const auto work = [&](int worker) {
    for (size_t i; (i = next++) < n;) f(i, worker);
  };
  std::vector<std::thread> threads;
  for (int w = 1; w < workers; w++) threads.emplace_back(work, w);
  work(0);
  for (auto& t : threads) t.join();
}

class SearchPool {
  std::vector<std::unique_ptr<Search>> searches;

 public:
  explicit SearchPool(const Networks& networks, int workers = std::max(1, (int)std::thread::hardware_concurrency())) {
    for (int w = 0; w < workers; w++) {
      searches.emplace_back(new Search(networks));
      searches[w]->random = Random{(uint64_t)w};
    }
  }
  int size() const { return (int)searches.size(); }
  Search& operator[](int w) { return *searches[w]; }

  // Solves all of these positions, and calls done(search, lane, i) for number i. Calls that share a
  // search come one after the other; others may come at the same time.
  template <class F, class G>
  void solve(const std::vector<const Position*>& positions, F ready, G done) {
    std::map<const Turn*, std::vector<int>> same;
    for (size_t i = 0; i < positions.size(); i++) same[&positions[i]->turn()].push_back((int)i);
    std::vector<std::vector<int>> batches;
    for (const auto& s : same)
      for (size_t a = 0; a < s.second.size(); a += LANES) batches.emplace_back(s.second.begin() + a, s.second.begin() + std::min(s.second.size(), a + LANES));
    parallel(batches.size(), size(), [&](size_t b, int w) {
      std::vector<const Position*> batch;
      for (int i : batches[b]) batch.push_back(positions[i]);
      searches[w]->solve(batch);
      ready(*searches[w], batches[b]);
      searches[w]->follow();
      for (size_t lane = 0; lane < batch.size(); lane++) done(*searches[w], (int)lane, batches[b][lane]);
    });
  }
  template <class G>
  void solve(const std::vector<const Position*>& positions, G done) {
    solve(positions, [](Search&, const std::vector<int>&) {}, done);
  }
};

}  // namespace coup
