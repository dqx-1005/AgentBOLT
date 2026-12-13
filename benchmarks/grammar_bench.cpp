// AgentBOLT E0 grammar-checking benchmark harness.
//
// This harness deliberately reuses llama.cpp's own grammar engine and the
// integration-test access path (null vocab, llama_grammar_init_impl,
// llama_grammar_reject_candidates_for_stack, llama_grammar_accept_token).
// It does NOT implement a grammar parser or a model.
//
// The timed workload simulates constrained decoding with teacher forcing:
//   * an action string (valid by construction) is tokenized into static pieces;
//   * at every step the grammar mask is evaluated over the whole piece
//     vocabulary (the same work llama_grammar_apply_impl does over a vocab);
//   * the gold next piece must survive the mask, then is accepted.
// This keeps real grammar checking as the dominant measured operation and
// makes the runtime deterministic.
//
// Scenarios:
//   ALF     : ALFWorld-style action grammar
//   WEB     : WebShop-style action grammar
//   COMPUTE : arithmetic-heavy negative control (same loop shape, no grammar)
//
// Exit code 0 only if the internal correctness checks pass.

#include "llama-grammar.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

// ---------------------------------------------------------------------------
// small utilities
// ---------------------------------------------------------------------------

static void fail(const char * what) {
    std::fprintf(stderr, "BENCH-FAIL: %s\n", what);
    std::exit(2);
}

static void dedup_append(std::vector<std::string> & out,
                         std::unordered_map<std::string, bool> & seen,
                         const std::vector<std::string> & in) {
    for (const auto & s : in) {
        if (s.empty()) continue;
        if (seen.emplace(s, true).second) out.push_back(s);
    }
}

static uint64_t mix64(uint64_t x) {
    x ^= x >> 30; x *= 0xbf58476d1ce4e5b9ULL;
    x ^= x >> 27; x *= 0x94d049bb133111ebULL;
    x ^= x >> 31;
    return x;
}

// ---------------------------------------------------------------------------
// scenario data
// ---------------------------------------------------------------------------

#if defined(BENCH_SCENARIO_ALF)
static const char * scenario_name() { return "alfworld"; }

static const char * kObjects[] = {
    "apple", "tomato", "lettuce", "egg", "potato", "bread", "mug", "cup",
    "plate", "bowl", "knife", "fork", "spoon", "pan", "pot", "towel",
    "soap", "sponge", "book", "pen", "pencil", "remote", "key", "coin",
    "watch", "cellphone", "laptop", "statue", "vase", "plant", "garbage",
    "tissue", "box", "bottle", "can", "jar", "kettle", "toaster",
};
static const char * kReceptacles[] = {
    "countertop", "fridge", "microwave", "stove", "sink", "cabinet",
    "drawer", "shelf", "table", "desk", "bed", "sofa", "armchair",
    "dresser", "garbagecan", "toilet", "bathtub", "oven", "dishwasher",
    "coffee table", "dining table", "side table", "washing machine",
};

static std::string grammar_text() {
    std::string g;
    g += "root ::= go | take | put | open | close | toggle | clean | heat | cool | use | look | inventory | examine\n";
    g += "go ::= \"go to \" receptacle\n";
    g += "take ::= \"take \" object \" from \" receptacle\n";
    g += "put ::= \"put \" object \" in \" receptacle | \"put \" object \" on \" receptacle\n";
    g += "open ::= \"open \" receptacle\n";
    g += "close ::= \"close \" receptacle\n";
    g += "toggle ::= \"toggle \" receptacle\n";
    g += "clean ::= \"clean \" object \" with \" receptacle\n";
    g += "heat ::= \"heat \" object \" with \" receptacle\n";
    g += "cool ::= \"cool \" object \" with \" receptacle\n";
    g += "use ::= \"use \" object\n";
    g += "look ::= \"look\"\n";
    g += "inventory ::= \"inventory\"\n";
    g += "examine ::= \"examine \" object\n";
    g += "object ::= ";
    bool first = true;
    for (const char * o : kObjects) {
        if (!first) g += " | ";
        g += "\""; g += o; g += "\"";
        first = false;
    }
    g += "\nreceptacle ::= ";
    first = true;
    for (const char * r : kReceptacles) {
        if (!first) g += " | ";
        g += "\""; g += r; g += "\"";
        first = false;
    }
    g += "\n";
    return g;
}

static std::vector<std::string> action_strings() {
    std::vector<std::string> a;
    for (const char * o : kObjects) for (const char * r : kReceptacles) {
        a.push_back(std::string("take ") + o + " from " + r);
    }
    // keep the corpus broad but not exhaustive: one pair per object
    size_t i = 0;
    for (const char * o : kObjects) {
        const char * r = kReceptacles[i % (sizeof(kReceptacles) / sizeof(kReceptacles[0]))];
        a.push_back(std::string("put ") + o + " in " + r);
        a.push_back(std::string("put ") + o + " on " + r);
        a.push_back(std::string("clean ") + o + " with " + r);
        a.push_back(std::string("heat ") + o + " with " + r);
        a.push_back(std::string("cool ") + o + " with " + r);
        ++i;
    }
    for (const char * r : kReceptacles) {
        a.push_back(std::string("go to ") + r);
        a.push_back(std::string("open ") + r);
        a.push_back(std::string("close ") + r);
        a.push_back(std::string("toggle ") + r);
    }
    for (const char * o : kObjects) {
        a.push_back(std::string("use ") + o);
        a.push_back(std::string("examine ") + o);
    }
    a.push_back("look");
    a.push_back("inventory");
    return a;
}

static std::vector<std::string> vocab_pieces() {
    std::vector<std::string> v;
    std::unordered_map<std::string, bool> seen;
    dedup_append(v, seen, {
        "go", "to", "take", "from", "put", "in", "on", "open", "close",
        "toggle", "clean", "with", "heat", "cool", "use", "look",
        "inventory", "examine", " ", "in/on",
        // distractors: valid pieces that the grammar must reject in context
        "the", "a", "an", "red", "blue", "large", "small", "under", "near",
        "quickly", "jump", "fly", "pick", "drop", "hello", "world", "please",
        "again", "stop", "start", "north", "south", "east", "west",
    });
    std::vector<std::string> objs(std::begin(kObjects), std::end(kObjects));
    std::vector<std::string> recs(std::begin(kReceptacles), std::end(kReceptacles));
    dedup_append(v, seen, objs);
    dedup_append(v, seen, recs);
    return v;
}

static std::vector<std::pair<std::string, bool>> verify_strings() {
    return {
        {"go to countertop", true},
        {"take apple from fridge", true},
        {"put mug on coffee table", true},
        {"clean plate with sink", true},
        {"inventory", true},
        {"look", true},
        {"go to", false},
        {"go kitchen", false},
        {"take apple", false},
        {"open apple", false},
        {"put mug in/on fridge", false},
        {"fly to kitchen", false},
        {"", false},
    };
}
#endif  // BENCH_SCENARIO_ALF

#if defined(BENCH_SCENARIO_WEB)
static const char * scenario_name() { return "webshop"; }

static const char * kQueries[] = {
    "wireless headphones", "running shoes", "coffee maker", "yoga mat",
    "phone case", "gaming mouse", "usb cable", "desk lamp", "office chair",
    "waterproof backpack", "stainless steel bottle", "bluetooth speaker",
};
static const char * kElements[] = {
    "add to cart", "buy now", "description", "features", "reviews",
    "next >", "< prev", "size", "color", "1", "2", "3", "4", "5",
};
static const char * kOptions[] = {
    "small", "medium", "large", "x-large", "red", "blue", "black",
    "white", "cotton", "leather", "12", "13", "14",
};

static std::string grammar_text() {
    std::string g;
    g += "root ::= search | click | select | cart | buy | back | next | prev\n";
    g += "search ::= \"search[\" query \"]\"\n";
    g += "query ::= qword | qword \" \" query\n";
    g += "click ::= \"click[\" element \"]\"\n";
    g += "select ::= \"select[\" option \"]\"\n";
    g += "cart ::= \"add to cart\"\n";
    g += "buy ::= \"buy now\"\n";
    g += "back ::= \"back to search\"\n";
    g += "next ::= \"next page\"\n";
    g += "prev ::= \"prev page\"\n";
    g += "qword ::= ";
    bool first = true;
    for (const char * q : kQueries) {
        // split query into words here so the grammar accepts arbitrary combos
        std::string s(q);
        size_t p = 0;
        while (p < s.size()) {
            size_t e = s.find(' ', p);
            if (e == std::string::npos) e = s.size();
            if (!first) g += " | ";
            g += "\""; g += s.substr(p, e - p); g += "\"";
            first = false;
            p = e + 1;
        }
    }
    g += "\nelement ::= ";
    first = true;
    for (const char * e : kElements) {
        if (!first) g += " | ";
        g += "\""; g += e; g += "\"";
        first = false;
    }
    g += "\noption ::= ";
    first = true;
    for (const char * o : kOptions) {
        if (!first) g += " | ";
        g += "\""; g += o; g += "\"";
        first = false;
    }
    g += "\n";
    return g;
}

static std::vector<std::string> action_strings() {
    std::vector<std::string> a;
    for (const char * q : kQueries) a.push_back(std::string("search[") + q + "]");
    for (const char * e : kElements) a.push_back(std::string("click[") + e + "]");
    for (const char * o : kOptions) a.push_back(std::string("select[") + o + "]");
    a.push_back("add to cart");
    a.push_back("buy now");
    a.push_back("back to search");
    a.push_back("next page");
    a.push_back("prev page");
    return a;
}

static std::vector<std::string> vocab_pieces() {
    std::vector<std::string> v;
    std::unordered_map<std::string, bool> seen;
    dedup_append(v, seen, {
        "search", "click", "select", "add", "to", "cart", "buy", "now",
        "back", "next", "page", "prev", "[", "]", " ", ">", "<", "-",
        // distractors
        "the", "a", "an", "price", "stock", "details", "product", "item",
        "hello", "world", "please", "again", "jump", "fly", "pick", "drop",
    });
    std::vector<std::string> qs, es, os;
    for (const char * q : kQueries) {
        std::string s(q);
        size_t p = 0;
        while (p < s.size()) {
            size_t e = s.find(' ', p);
            if (e == std::string::npos) e = s.size();
            qs.push_back(s.substr(p, e - p));
            p = e + 1;
        }
    }
    for (const char * e : kElements) es.push_back(e);
    for (const char * o : kOptions) os.push_back(o);
    dedup_append(v, seen, qs);
    dedup_append(v, seen, es);
    dedup_append(v, seen, os);
    return v;
}

static std::vector<std::pair<std::string, bool>> verify_strings() {
    return {
        {"search[wireless headphones]", true},
        {"search[red shoes]", false},  // "red" is not a query word
        {"click[add to cart]", true},
        {"select[medium]", true},
        {"buy now", true},
        {"next page", true},
        {"search wireless", false},
        {"search[]", false},
        {"click[small", false},
        {"buy now please", false},
        {"select[red]", true},
        {"", false},
    };
}
#endif  // BENCH_SCENARIO_WEB

#if defined(BENCH_SCENARIO_COMPUTE)
static const char * scenario_name() { return "compute"; }

static const char * kObjects[] = {
    "apple", "tomato", "lettuce", "egg", "potato", "bread", "mug", "cup",
    "plate", "bowl", "knife", "fork", "spoon", "pan", "pot", "towel",
    "soap", "sponge", "book", "pen", "pencil", "remote", "key", "coin",
    "watch", "cellphone", "laptop", "statue", "vase", "plant", "garbage",
    "tissue", "box", "bottle", "can", "jar", "kettle", "toaster",
};
static const char * kReceptacles[] = {
    "countertop", "fridge", "microwave", "stove", "sink", "cabinet",
    "drawer", "shelf", "table", "desk", "bed", "sofa", "armchair",
    "dresser", "garbagecan", "toilet", "bathtub", "oven", "dishwasher",
    "coffee table", "dining table", "side table", "washing machine",
};

// No grammar string in the negative control.
static std::string grammar_text() { return std::string(); }

static std::vector<std::string> action_strings() {
    std::vector<std::string> a;
    for (const char * o : kObjects) for (const char * r : kReceptacles) {
        a.push_back(std::string("take ") + o + " from " + r);
    }
    for (const char * r : kReceptacles) {
        a.push_back(std::string("go to ") + r);
        a.push_back(std::string("open ") + r);
        a.push_back(std::string("close ") + r);
        a.push_back(std::string("toggle ") + r);
    }
    for (const char * o : kObjects) {
        a.push_back(std::string("use ") + o);
        a.push_back(std::string("examine ") + o);
    }
    a.push_back("look");
    a.push_back("inventory");
    return a;
}

static std::vector<std::string> vocab_pieces() {
    std::vector<std::string> v;
    std::unordered_map<std::string, bool> seen;
    dedup_append(v, seen, {
        "go", "to", "take", "from", "put", "in", "on", "open", "close",
        "toggle", "clean", "with", "heat", "cool", "use", "look",
        "inventory", "examine", " ", "in/on",
        "the", "a", "an", "red", "blue", "large", "small", "under", "near",
        "quickly", "jump", "fly", "pick", "drop", "hello", "world", "please",
        "again", "stop", "start", "north", "south", "east", "west",
    });
    std::vector<std::string> objs(std::begin(kObjects), std::end(kObjects));
    std::vector<std::string> recs(std::begin(kReceptacles), std::end(kReceptacles));
    dedup_append(v, seen, objs);
    dedup_append(v, seen, recs);
    return v;
}

static std::vector<std::pair<std::string, bool>> verify_strings() {
    // Correctness for the control is determinism, checked by the caller.
    return {};
}
#endif  // BENCH_SCENARIO_COMPUTE

// ---------------------------------------------------------------------------
// vocabulary / tokenizer
// ---------------------------------------------------------------------------

struct Tokenizer {
    std::vector<std::string> pieces;
    std::vector<std::vector<uint32_t>> decoded;
    std::vector<size_t> order;  // piece indices, longest first

    void build(const std::vector<std::string> & in) {
        pieces = in;
        order.resize(pieces.size());
        for (size_t i = 0; i < order.size(); ++i) order[i] = i;
        std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) {
            return pieces[a].size() > pieces[b].size();
        });
        decoded.reserve(pieces.size());
        for (const auto & p : pieces) {
            auto d = llama_grammar_decode_utf8(p, llama_partial_utf8{0, 0});
            if (d.second.n_remain != 0) fail("non-ASCII piece in static vocabulary");
            decoded.push_back(std::move(d.first));
        }
    }

    bool tokenize(const std::string & s, std::vector<int> & out) const {
        out.clear();
        size_t pos = 0;
        while (pos < s.size()) {
            bool found = false;
            for (size_t idx : order) {
                const std::string & p = pieces[idx];
                if (p.size() <= s.size() - pos && s.compare(pos, p.size(), p) == 0) {
                    out.push_back(static_cast<int>(idx));
                    pos += p.size();
                    found = true;
                    break;
                }
            }
            if (!found) return false;
        }
        return true;
    }
};

// ---------------------------------------------------------------------------
// grammar helpers (adapted from llama.cpp tests/test-grammar-integration.cpp)
// ---------------------------------------------------------------------------

static llama_grammar * build_grammar(const std::string & text) {
    return llama_grammar_init_impl(nullptr, text.c_str(), "root", false, nullptr, 0, nullptr, 0);
}

static bool rejects_contain(const std::vector<llama_grammar_candidate> & rejects, int gold);

// Evaluate the real sampling mask over the full static vocabulary.
// Returns the number of candidate stack evaluations performed.
static uint64_t eval_mask(llama_grammar & g, const Tokenizer & tok,
                          std::vector<llama_grammar_candidate> & cands,
                          size_t & allowed, size_t & rejected,
                          bool & gold_allowed, int gold) {
    cands.clear();
    cands.reserve(tok.pieces.size());
    for (size_t i = 0; i < tok.pieces.size(); ++i) {
        cands.push_back(llama_grammar_candidate{
            i, tok.decoded[i].data(), llama_partial_utf8{0, 0},
            static_cast<llama_token>(i), false});
    }

    const auto & stacks = llama_grammar_get_stacks(&g);
    const auto & rules  = llama_grammar_get_rules(&g);
    std::vector<llama_grammar_candidate> rejects = cands;
    uint64_t evals = 0;
    for (const auto & stack : stacks) {
        evals += cands.size();
        rejects = llama_grammar_reject_candidates_for_stack(rules, stack, rejects);
        if (rejects.empty()) break;
    }
    rejected = rejects.size();
    allowed  = cands.size() - rejects.size();
    gold_allowed = !rejects_contain(rejects, gold);
    return evals;
}

static bool rejects_contain(const std::vector<llama_grammar_candidate> & rejects, int gold) {
    for (const auto & r : rejects) if (static_cast<int>(r.id) == gold) return true;
    return false;
}

// Full mask+accept path for a string. Used by --verify.
static bool check_string(const std::string & action, const Tokenizer & tok,
                         const std::string & grammar) {
    std::vector<int> ids;
    if (!tok.tokenize(action, ids)) return false;

    llama_grammar * g = build_grammar(grammar);
    if (g == nullptr) fail("grammar construction failed in verify");

    std::vector<llama_grammar_candidate> cands;
    size_t allowed = 0, rejected = 0;

    for (int id : ids) {
        bool gold_allowed = false;
        eval_mask(*g, tok, cands, allowed, rejected, gold_allowed, id);
        if (!gold_allowed) { llama_grammar_free_impl(g); return false; }
        try {
            llama_grammar_accept_token(*g, static_cast<llama_token>(id), tok.pieces[id]);
        } catch (const std::runtime_error &) {
            llama_grammar_free_impl(g);
            return false;
        }
    }

    bool complete = false;
    for (const auto & stack : llama_grammar_get_stacks(g)) {
        if (stack.empty()) { complete = true; break; }
    }
    llama_grammar_free_impl(g);
    return complete;
}

// ---------------------------------------------------------------------------
// main workload
// ---------------------------------------------------------------------------

struct Options {
    uint64_t iterations = 2000;
    uint64_t warmup = 50;
    uint64_t seed = 0xA17B017ULL;
    bool verify = false;
};

static uint64_t rng_next(uint64_t & s) {
    s ^= s << 13; s ^= s >> 7; s ^= s << 17;
    return s;
}

static int run_verify(const Tokenizer & tok, const std::string & grammar) {
    int failures = 0;
    const auto cases = verify_strings();
    for (const auto & [s, expected] : cases) {
        bool got = check_string(s, tok, grammar);
        if (got != expected) {
            std::fprintf(stderr, "VERIFY-FAIL scenario=%s string=\"%s\" expected=%d got=%d\n",
                         scenario_name(), s.c_str(), expected, got);
            ++failures;
        }
    }
    std::printf("VERIFY scenario=%s cases=%zu failures=%d\n",
                scenario_name(), cases.size(), failures);
    return failures == 0 ? 0 : 1;
}

static int run_grammar(const Options & opt, const Tokenizer & tok,
                       const std::string & grammar,
                       const std::vector<std::vector<int>> & action_tokens) {
    llama_grammar * g = build_grammar(grammar);
    if (g == nullptr) fail("grammar construction failed");
    const llama_grammar_stacks stacks_org = llama_grammar_get_stacks(g);
    const llama_partial_utf8  partial_org = g->partial_utf8;

    std::vector<llama_grammar_candidate> cands;
    size_t allowed = 0, rejected = 0;
    uint64_t checksum = 0xC0FFEE123456789ULL;
    uint64_t steps = 0, evals = 0, allowed_total = 0, rejected_total = 0;

    auto do_action = [&](uint64_t ai, bool timed) {
        const auto & ids = action_tokens[ai % action_tokens.size()];
        llama_grammar_stacks & stacks = llama_grammar_get_stacks(g);
        stacks = stacks_org;
        g->partial_utf8 = partial_org;
        for (int gold : ids) {
            bool gold_allowed = false;
            uint64_t e = eval_mask(*g, tok, cands, allowed, rejected, gold_allowed, gold);
            if (!gold_allowed) {
                fail("gold piece rejected by grammar mask");
            }
            try {
                llama_grammar_accept_token(*g, static_cast<llama_token>(gold), tok.pieces[gold]);
            } catch (const std::runtime_error & ex) {
                std::fprintf(stderr, "accept threw: %s\n", ex.what());
                fail("gold piece not accepted by grammar");
            }
            if (timed) {
                ++steps; evals += e;
                allowed_total += allowed; rejected_total += rejected;
                checksum = mix64(checksum ^ (uint64_t)gold);
                checksum = mix64(checksum + allowed * 1315423911ULL + rejected);
            }
        }
        bool complete = false;
        for (const auto & stack : llama_grammar_get_stacks(g)) {
            if (stack.empty()) { complete = true; break; }
        }
        if (!complete) fail("action did not complete the grammar");
    };

    uint64_t rng = opt.seed;
    for (uint64_t i = 0; i < opt.warmup; ++i) do_action(i + rng, false);

    const auto t0 = std::chrono::steady_clock::now();
    for (uint64_t i = 0; i < opt.iterations; ++i) {
        do_action(rng_next(rng) + i, true);
    }
    const auto t1 = std::chrono::steady_clock::now();
    const uint64_t elapsed_ns =
        std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count();

    llama_grammar_free_impl(g);

    std::printf("RESULT scenario=%s mode=grammar iterations=%llu warmup=%llu "
                "pieces=%zu actions=%zu steps=%llu mask_evals=%llu allowed=%llu rejected=%llu "
                "elapsed_ns=%llu checksum=%016llx status=OK\n",
                scenario_name(),
                (unsigned long long)opt.iterations, (unsigned long long)opt.warmup,
                tok.pieces.size(), action_tokens.size(),
                (unsigned long long)steps, (unsigned long long)evals,
                (unsigned long long)allowed_total, (unsigned long long)rejected_total,
                (unsigned long long)elapsed_ns, (unsigned long long)checksum);
    return 0;
}

static int run_compute(const Options & opt, const Tokenizer & tok,
                       const std::vector<std::vector<int>> & action_tokens) {
    // Same loop shape as the grammar path, but the per-candidate work is
    // arithmetic only. No grammar object is built or touched.
    uint64_t checksum = 0xC0FFEE123456789ULL;
    uint64_t steps = 0, evals = 0;
    const uint64_t rounds = 4;

    auto do_action = [&](uint64_t ai, bool timed) {
        const auto & ids = action_tokens[ai % action_tokens.size()];
        for (int gold : ids) {
            uint64_t h = checksum;
            for (size_t i = 0; i < tok.pieces.size(); ++i) {
                uint64_t v = mix64(h ^ (uint64_t)i ^ (uint64_t)gold);
                const std::string & p = tok.pieces[i];
                for (int r = 0; r < (int)rounds; ++r) {
                    for (unsigned char ch : p) v = mix64(v ^ ch);
                }
                h += v;
            }
            checksum = mix64(h + (uint64_t)gold);
            if (timed) {
                ++steps;
                evals += tok.pieces.size();
                checksum = mix64(checksum ^ 0x9E3779B97F4A7C15ULL);
            }
        }
    };

    uint64_t rng = opt.seed;
    for (uint64_t i = 0; i < opt.warmup; ++i) do_action(i + rng, false);

    const auto t0 = std::chrono::steady_clock::now();
    for (uint64_t i = 0; i < opt.iterations; ++i) {
        do_action(rng_next(rng) + i, true);
    }
    const auto t1 = std::chrono::steady_clock::now();
    const uint64_t elapsed_ns =
        std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count();

    std::printf("RESULT scenario=%s mode=compute iterations=%llu warmup=%llu "
                "pieces=%zu actions=%zu steps=%llu mask_evals=%llu allowed=0 rejected=0 "
                "elapsed_ns=%llu checksum=%016llx status=OK\n",
                scenario_name(),
                (unsigned long long)opt.iterations, (unsigned long long)opt.warmup,
                tok.pieces.size(), action_tokens.size(),
                (unsigned long long)steps, (unsigned long long)evals,
                (unsigned long long)elapsed_ns, (unsigned long long)checksum);
    return 0;
}

int main(int argc, char ** argv) {
    Options opt;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--verify") == 0) {
            opt.verify = true;
        } else if (std::strcmp(argv[i], "--iterations") == 0 && i + 1 < argc) {
            opt.iterations = std::strtoull(argv[++i], nullptr, 10);
        } else if (std::strcmp(argv[i], "--warmup") == 0 && i + 1 < argc) {
            opt.warmup = std::strtoull(argv[++i], nullptr, 10);
        } else if (std::strcmp(argv[i], "--seed") == 0 && i + 1 < argc) {
            opt.seed = std::strtoull(argv[++i], nullptr, 16);
        } else {
            std::fprintf(stderr, "usage: %s [--verify] [--iterations N] [--warmup N] [--seed HEX]\n", argv[0]);
            return 2;
        }
    }

    const std::string grammar = grammar_text();
    Tokenizer tok;
    tok.build(vocab_pieces());

    if (opt.verify) return run_verify(tok, grammar);

    std::vector<std::vector<int>> action_tokens;
    for (const auto & a : action_strings()) {
        std::vector<int> ids;
        if (!tok.tokenize(a, ids)) {
            std::fprintf(stderr, "cannot tokenize action: %s\n", a.c_str());
            return 2;
        }
        action_tokens.push_back(std::move(ids));
    }
    if (action_tokens.empty()) fail("empty action corpus");

#if defined(BENCH_SCENARIO_COMPUTE)
    return run_compute(opt, tok, action_tokens);
#else
    return run_grammar(opt, tok, grammar, action_tokens);
#endif
}
