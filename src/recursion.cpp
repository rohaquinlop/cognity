#include "../include/recursion.h"

#include <algorithm>
#include <limits>

namespace {

constexpr std::size_t kUnset = std::numeric_limits<std::size_t>::max();

struct Frame {
  std::size_t def;
  std::size_t next;
};

struct TarjanState {
  const std::vector<std::vector<CallEdge>>& edges;
  std::vector<std::size_t> index;
  std::vector<std::size_t> low;
  std::vector<std::size_t> component;
  std::vector<bool> on_stack;
  std::vector<std::size_t> stack;
  std::vector<Frame> frames;
  std::size_t counter{0};

  explicit TarjanState(const std::vector<std::vector<CallEdge>>& graph)
      : edges(graph),
        index(graph.size(), kUnset),
        low(graph.size(), 0),
        component(graph.size(), kUnset),
        on_stack(graph.size(), false) {}
};

void tarjan_visit(TarjanState& state, std::size_t v) {
  state.index[v] = state.low[v] = state.counter++;
  state.stack.push_back(v);
  state.on_stack[v] = true;
  state.frames.push_back({.def = v, .next = 0});
}

bool tarjan_process_edge(TarjanState& state, std::size_t v) {
  Frame& frame = state.frames.back();
  if (frame.next >= state.edges[v].size()) return false;
  const std::size_t w = state.edges[v][frame.next++].callee;
  if (state.index[w] == kUnset)
    tarjan_visit(state, w);
  else if (state.on_stack[w])
    state.low[v] = std::min(state.low[v], state.index[w]);
  return true;
}

void tarjan_pop_component(TarjanState& state, std::size_t v) {
  std::size_t w = kUnset;
  while (w != v) {
    w = state.stack.back();
    state.stack.pop_back();
    state.on_stack[w] = false;
    state.component[w] = v;
  }
}

void tarjan_finish_vertex(TarjanState& state, std::size_t v) {
  if (state.low[v] == state.index[v]) tarjan_pop_component(state, v);
  state.frames.pop_back();
  if (!state.frames.empty()) {
    const std::size_t parent = state.frames.back().def;
    state.low[parent] = std::min(state.low[parent], state.low[v]);
  }
}

std::vector<std::size_t> strongly_connected_components(
  const std::vector<std::vector<CallEdge>>& edges) {
  const std::size_t n = edges.size();
  TarjanState state(edges);
  for (std::size_t root = 0; root < n; ++root) {
    if (state.index[root] != kUnset) continue;
    tarjan_visit(state, root);
    while (!state.frames.empty()) {
      const std::size_t v = state.frames.back().def;
      if (tarjan_process_edge(state, v)) continue;
      tarjan_finish_vertex(state, v);
    }
  }
  return state.component;
}

}  // namespace

std::vector<RecursiveDef> recursive_defs_from_graph(
  const std::vector<uint32_t>& def_starts,
  const std::vector<std::vector<CallEdge>>& edges) {
  const auto component = strongly_connected_components(edges);
  std::vector<std::size_t> sizes(edges.size(), 0);
  for (std::size_t c : component) ++sizes[c];
  std::vector<RecursiveDef> out;
  for (std::size_t id = 0; id < edges.size(); ++id) {
    const std::size_t c = component[id];
    for (const auto& e : edges[id]) {
      if (component[e.callee] == c && (sizes[c] > 1 || e.callee == id)) {
        out.push_back({.def_start_byte = def_starts[id], .call = e.call});
        break;
      }
    }
  }
  return out;
}
