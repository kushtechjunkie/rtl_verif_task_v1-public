// Harness for inflate (see instruction.md). Verilator C++ testbench.
//
// Usage: tb CASE_FILE    prints "CASE_COMPLETE ..." on success, "FAIL edge N: reason" and exits 1 otherwise.
//
// Case file: one key per line, '#' starts a comment.
//   seed S          random seed for timing and RAM contents
//   limit E         fail if not finished by edge E (default 2000000)
//   budget E        the last done handshake must be at or before edge E
//   p_in P          chance per cycle that the harness offers an input word it has
//   p_out P         chance per cycle that out_ready is high
//   p_done P        chance per cycle that done_ready is high
//   p_early P       chance per cycle that the next stream's first word is offered before the current
//                   stream's done handshake (the engine must not take it)
//   stream MODE     starts a stream (MODE 0 raw, 1 zlib, 2 gzip)
//   in HEX          input bytes of the stream (any number of lines)
//   exp STATUS LEN POS
//   out HEX         expected output bytes (any number of lines)
//   end             ends the stream
#include "Vinflate.h"
#include "verilated.h"
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <random>
#include <sstream>
#include <string>
#include <vector>

static uint64_t edge_no = 0;

[[noreturn]] static void fail(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    char buf[1024];
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    printf("FAIL edge %llu: %s\n", (unsigned long long)edge_no, buf);
    fflush(stdout);
    exit(1);
}

struct Stream {
    int mode = 0;
    std::vector<uint8_t> in, out;
    int status = -1;
    uint32_t len = 0, pos = 0;
};

static std::vector<Stream> streams;
static uint64_t seed = 1, limit = 2000000, budget = 0;
static double p_in = 1, p_out = 1, p_done = 1, p_early = 0;
static std::mt19937_64 rng;
static bool chance(double p) {
    return p >= 1.0 || (p > 0 && std::uniform_real_distribution<double>(0, 1)(rng) < p);
}

static void hexbytes(const std::string& s, std::vector<uint8_t>& v) {
    for (size_t i = 0; i + 1 < s.size(); i += 2) v.push_back((uint8_t)std::stoul(s.substr(i, 2), nullptr, 16));
}

static void load(const char* path) {
    std::ifstream f(path);
    if (!f) fail("cannot open %s", path);
    std::string line;
    Stream* cur = nullptr;
    while (std::getline(f, line)) {
        auto h = line.find('#');
        if (h != std::string::npos) line = line.substr(0, h);
        std::istringstream is(line);
        std::string k;
        if (!(is >> k)) continue;
        if (k == "seed") is >> seed;
        else if (k == "limit") is >> limit;
        else if (k == "budget") is >> budget;
        else if (k == "p_in") is >> p_in;
        else if (k == "p_out") is >> p_out;
        else if (k == "p_done") is >> p_done;
        else if (k == "p_early") is >> p_early;
        else if (k == "stream") { streams.emplace_back(); cur = &streams.back(); is >> cur->mode; }
        else if (k == "in" && cur) { std::string x; while (is >> x) hexbytes(x, cur->in); }
        else if (k == "out" && cur) { std::string x; while (is >> x) hexbytes(x, cur->out); }
        else if (k == "exp" && cur) is >> cur->status >> cur->len >> cur->pos;
        else if (k == "end") cur = nullptr;
        else fail("bad case line: %s", line.c_str());
    }
    for (auto& s : streams) {
        if (s.in.empty()) fail("case has an empty stream");
        if (s.status < 0 || s.out.size() != s.len) fail("case stream without a consistent exp line");
    }
}

int main(int argc, char** argv) {
    if (argc < 2) fail("usage: tb CASE_FILE");
    load(argv[1]);
    bool trace = getenv("TB_TRACE") != nullptr;
    rng.seed(seed);
    Verilated::randSeed((int)(seed & 0x7fffffff));
    auto* top = new Vinflate;

    std::vector<uint32_t> ram(8192);
    for (auto& w : ram) w = (uint32_t)rng();

    // input driver state
    size_t in_s = 0, in_off = 0;      // stream and byte offset of the word to offer next
    bool off_v = false;               // a word is being offered
    uint32_t off_d = 0; int off_nb = 0; bool off_last = false; int off_mode = 0; size_t off_s = 0;
    size_t done_s = 0;                // stream whose done is expected next
    std::vector<bool> in_finished(streams.size() + 1, false), out_finished(streams.size() + 1, false);
    size_t out_s = 0, out_off = 0;    // stream and byte offset of the next expected output byte
    auto skip_empty_out = [&]() {
        while (out_s < streams.size() && streams[out_s].len == 0 && !out_finished[out_s]) { out_finished[out_s] = true; out_s++; out_off = 0; }
    };
    skip_empty_out();

    // previous-cycle values for stability checks
    bool p_ov = false, p_dv = false;
    uint32_t p_od = 0; int p_onb = 0; bool p_ol = false;
    int p_ds = 0; uint32_t p_dl = 0, p_dp = 0;
    bool rd_pending = false; uint64_t rd_val = 0;

    top->clk = 0;
    top->rst = 1;
    top->eval();
    uint64_t idle_after = 0;
    for (;;) {
        uint64_t e = edge_no + 1;          // the edge that ends this cycle
        bool in_rst = e <= 4;
        top->rst = in_rst;
        // ---- drive inputs for this cycle
        if (!in_rst) {
            if (!off_v && in_s < streams.size()) {
                bool allowed = (in_s == done_s) ? true : (in_s == done_s + 1 && chance(p_early));
                if (allowed && chance(p_in)) {
                    const Stream& s = streams[in_s];
                    size_t n = std::min<size_t>(4, s.in.size() - in_off);
                    off_d = 0;
                    for (size_t i = 0; i < 4; i++) off_d |= (uint32_t)(i < n ? s.in[in_off + i] : (uint8_t)rng()) << (8 * i);
                    off_nb = (int)n - 1;
                    off_last = in_off + n == s.in.size();
                    off_mode = s.mode;
                    off_s = in_s;
                    off_v = true;
                }
            }
            top->in_valid = off_v;
            top->in_data = off_v ? off_d : (uint32_t)rng();
            top->in_nb = off_v ? off_nb : (rng() & 3);
            top->in_last = off_v ? off_last : (rng() & 1);
            top->in_mode = off_v ? off_mode : (rng() & 3);
            top->out_ready = chance(p_out);
            top->done_ready = chance(p_done);
        } else {
            top->in_valid = 0; top->in_data = 0; top->in_nb = 0; top->in_last = 0; top->in_mode = 0;
            top->out_ready = 0; top->done_ready = 0;
        }
        // RAM read data for this cycle
        top->win_rd_data = rd_pending ? rd_val : rng();
        top->eval();

        // ---- sample outputs before the edge
        bool iv = top->in_valid, ir = top->in_ready;
        bool ov = top->out_valid, orr = top->out_ready;
        uint32_t od = top->out_data; int onb = top->out_nb; bool ol = top->out_last;
        bool dv = top->done_valid, dr = top->done_ready;
        int ds = top->done_status; uint32_t dl = top->done_len, dp = top->done_pos;
        bool we = top->win_wr_en; uint32_t wa = top->win_wr_addr; uint64_t wd = top->win_wr_data; int wbe = top->win_wr_be;
        bool re = top->win_rd_en; uint32_t ra = top->win_rd_addr;

        // ---- edge
        top->clk = 1;
        top->eval();
        edge_no = e;
        top->clk = 0;
        top->eval();
        if (in_rst) { rd_pending = false; continue; }

        // stability rules (cycle before this one)
        if (p_ov && !ov) fail("out_valid dropped before its handshake");
        if (p_ov && (od != p_od || onb != p_onb || ol != p_ol)) fail("out payload changed before its handshake");
        if (p_dv && !dv) fail("done_valid dropped before its handshake");
        if (p_dv && (ds != p_ds || dl != p_dl || dp != p_dp)) fail("done payload changed before its handshake");

        if (trace) {
            if (iv && ir) printf("[%llu] in %08x nb %d last %d\n", (unsigned long long)e, off_d, off_nb, off_last);
            if (ov && orr) printf("[%llu] out %08x nb %d last %d\n", (unsigned long long)e, od, onb, ol);
            if (dv && dr) printf("[%llu] done %d len %u pos %u\n", (unsigned long long)e, ds, dl, dp);
        }
        // input handshake
        if (iv && ir) {
            if (off_s != done_s) fail("took the first word of stream %zu before the done handshake of stream %zu", off_s, done_s);
            in_off += (size_t)off_nb + 1;
            if (off_last) { in_finished[in_s] = true; in_s++; in_off = 0; }
            off_v = false;
        }
        // output handshake
        if (ov && orr) {
            skip_empty_out();
            if (out_s >= streams.size()) fail("output beat after every stream's output is complete");
            if (out_s != done_s) fail("output beat for stream %zu before the done of stream %zu", out_s, done_s);
            const Stream& s = streams[out_s];
            int n = onb + 1;
            if (!ol && n != 4) fail("output beat with %d bytes without out_last", n);
            for (int i = 0; i < n; i++) {
                if (out_off + i >= s.len) fail("stream %zu: output byte %zu beyond the expected %u bytes", out_s, out_off + i, s.len);
                uint8_t b = (od >> (8 * i)) & 0xff;
                if (b != s.out[out_off + i])
                    fail("stream %zu: output byte %zu is %02x, expected %02x", out_s, out_off + i, b, s.out[out_off + i]);
            }
            out_off += n;
            if (ol) {
                if (out_off != s.len) fail("stream %zu: out_last after %zu bytes, expected %u", out_s, out_off, s.len);
                out_finished[out_s] = true; out_s++; out_off = 0;
                skip_empty_out();
            } else if (out_off == s.len) fail("stream %zu: final output byte without out_last", out_s);
        }
        // done handshake
        if (dv && dr) {
            if (done_s >= streams.size()) fail("done after every stream is complete");
            const Stream& s = streams[done_s];
            if (!in_finished[done_s]) fail("stream %zu: done before its in_last handshake", done_s);
            if (!out_finished[done_s]) fail("stream %zu: done before its last output beat", done_s);
            if (ds != s.status || dl != s.len || dp != s.pos)
                fail("stream %zu: done status %d len %u pos %u, expected status %d len %u pos %u",
                     done_s, ds, dl, dp, s.status, s.len, s.pos);
            done_s++;
            if (done_s == streams.size()) {
                if (budget && e > budget) fail("finished at edge %llu, budget %llu", (unsigned long long)e, (unsigned long long)budget);
                idle_after = e;
            }
        }
        // RAM: read-first, then write
        rd_pending = re;
        if (re) rd_val = (uint64_t)ram[ra & 8191] | (uint64_t)ram[(ra + 1) & 8191] << 32;
        if (we) {
            for (int i = 0; i < 8; i++)
                if (wbe >> i & 1) {
                    uint32_t a = (wa + (i >> 2)) & 8191;
                    int sh = 8 * (i & 3);
                    ram[a] = (ram[a] & ~(0xffu << sh)) | (uint32_t)((wd >> (8 * i)) & 0xff) << sh;
                }
        }

        p_ov = ov && !orr; p_od = od; p_onb = onb; p_ol = ol;
        p_dv = dv && !dr; p_ds = ds; p_dl = dl; p_dp = dp;

        if (idle_after && e > idle_after) {
            if (ov || dv) fail("output or done after the last stream (out_valid %d done_valid %d)", ov, dv);
            if (e >= idle_after + 64) break;
        }
        if (e >= limit) fail("not finished after %llu edges: %zu of %zu streams done", (unsigned long long)limit, done_s, streams.size());
    }
    printf("CASE_COMPLETE streams %zu cycles %llu\n", streams.size(), (unsigned long long)idle_after);
    delete top;
    return 0;
}
