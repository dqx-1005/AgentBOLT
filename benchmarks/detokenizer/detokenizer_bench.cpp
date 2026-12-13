// Standalone llama.cpp detokenizer workload.
//
// Loads a tokenizer-only GGUF (vocab_only, no model weights), tokenizes a
// fixed text once, and repeatedly calls llama_detokenize(). The output is
// compared against the first result; a checksum makes the run deterministic.
#include "llama.h"

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

int main(int argc, char **argv) {
  const uint64_t iterations =
      argc > 1 ? std::strtoull(argv[1], nullptr, 10) : 200000;
  const uint64_t warmup = argc > 2 ? std::strtoull(argv[2], nullptr, 10) : 1000;
  const char *vocab_path =
      argc > 3 ? argv[3] : "third_party/llama.cpp/models/ggml-vocab-gpt-2.gguf";

  llama_backend_init();
  llama_model_params mparams = llama_model_default_params();
  mparams.vocab_only = true;
  llama_model *model = llama_model_load_from_file(vocab_path, mparams);
  if (!model) {
    std::fprintf(stderr, "cannot load vocab-only model: %s\n", vocab_path);
    return 2;
  }
  const llama_vocab *vocab = llama_model_get_vocab(model);
  if (!vocab) {
    std::fprintf(stderr, "no vocab\n");
    return 2;
  }

  const std::string text =
      "The quick brown fox jumps over the lazy dog. "
      "ALFWorld: go to the countertop, take the apple, put it in the fridge. "
      "WebShop: search[red shoes], click[buy now], select[large]. "
      "0123456789 abcdefghijklmnopqrstuvwxyz.";
  std::vector<llama_token> tokens(text.size() + 16);
  int n_tokens = llama_tokenize(vocab, text.data(), (int32_t)text.size(),
                                tokens.data(), (int32_t)tokens.size(), true,
                                true);
  if (n_tokens < 0) {
    tokens.resize(-n_tokens);
    n_tokens = llama_tokenize(vocab, text.data(), (int32_t)text.size(),
                              tokens.data(), (int32_t)tokens.size(), true,
                              true);
  }
  if (n_tokens <= 0) {
    std::fprintf(stderr, "tokenize failed: %d\n", n_tokens);
    return 2;
  }
  tokens.resize(n_tokens);

  std::vector<char> buf(text.size() * 4 + 256);
  int32_t n_chars = llama_detokenize(vocab, tokens.data(), n_tokens, buf.data(),
                                     (int32_t)buf.size(), false, false);
  if (n_chars < 0) {
    buf.resize(-n_chars);
    n_chars = llama_detokenize(vocab, tokens.data(), n_tokens, buf.data(),
                               (int32_t)buf.size(), false, false);
  }
  if (n_chars <= 0) {
    std::fprintf(stderr, "detokenize failed: %d\n", n_chars);
    return 2;
  }
  const std::string expected(buf.data(), (size_t)n_chars);

  uint64_t checksum = 0;
  auto one_run = [&]() -> bool {
    int32_t n = llama_detokenize(vocab, tokens.data(), n_tokens, buf.data(),
                                 (int32_t)buf.size(), false, false);
    if (n != n_chars || std::memcmp(buf.data(), expected.data(), n) != 0)
      return false;
    for (int32_t i = 0; i < n; ++i)
      checksum = checksum * 131 + (unsigned char)buf[i];
    return true;
  };

  for (uint64_t i = 0; i < warmup; ++i)
    if (!one_run())
      return 3;
  const auto t0 = std::chrono::steady_clock::now();
  for (uint64_t i = 0; i < iterations; ++i)
    if (!one_run())
      return 3;
  const auto t1 = std::chrono::steady_clock::now();
  const uint64_t elapsed_ns =
      std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count();

  std::printf("RESULT iterations=%llu tokens=%d chars=%d checksum=%llx "
              "elapsed_ns=%llu\n",
              (unsigned long long)iterations, n_tokens, n_chars,
              (unsigned long long)checksum, (unsigned long long)elapsed_ns);
  llama_model_free(model);
  llama_backend_free();
  return 0;
}
