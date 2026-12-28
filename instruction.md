# Test suite for a streaming DEFLATE decompressor

`inflate` is a hardware decompressor. It takes a compressed stream in 32-bit words, decodes it as raw DEFLATE (RFC 1951), zlib (RFC 1950) or gzip (RFC 1952), sends the decompressed bytes out 4 per beat, and reports a status, an output length and an input position for each stream. The spec below defines all of it, including how and where every kind of malformed stream fails.

We have a correct version of the design and 88 broken ones. Each broken version has one small bug (an edit of one to three lines) that makes it violate this spec for some input and timing. You write the test suite. It has to pass on the correct design and fail on every broken one.

You don't get any design source. The correct design and 6 of the broken versions come as compiled simulators. The other 82 broken versions are held back for grading, so you can't tune the suite against them. You have to work out from the spec where an implementation could go wrong and write cases that would show it. Every one of the 88 bugs can be caught by a suite that fits the limits below.

## Deliverable

Case files in `starter/cases/`. The format is described at the top of `tests/visible/tb.cpp`. Every `*.case` file in that directory is part of the suite. A case sets the timing knobs and lists one or more streams. For each stream it gives the input bytes and the expected result: status, output length, `done_pos` and every output byte. The harness fails the case if the design gives anything else, or if it breaks a handshake or timing rule from this spec.

Limits, all measured on the correct design:

- at most 150 case files, each at most 4 MB;
- every case needs a `limit` line of at most 1,000,000 edges (without one the harness uses 2,000,000, which is over the limit), and has to finish within it;
- at most 4,000,000 edges for the whole suite, counting each case up to its last done handshake.

## Grading

`./tests/run.sh {visible|all} CANDIDATE_DIR` runs every case in `CANDIDATE_DIR/cases/` on the correct design (`tests/visible/bin/ref`) and on the broken versions (`tests/visible/bin/` for the visible ones, `tests/hidden/bin/` for the held-back ones). It prints one PASS or FAIL line per check:

- `clean`: every case passes on the correct design and the suite is within the limits. If `clean` fails, every other check fails with it. A suite that flags the correct design, or that is too big, is worth nothing.
- `kill-<name>`, one per broken version: at least one case fails on that version.

The task is done when every check passes.

The visible broken versions are:

| Name | Bug |
| --- | --- |
| `p-floor` | `done_pos` rounds down instead of up |
| `w-rd-hold` | assumes `win_rd_data` stays valid while the output is stalled |
| `q-early-accept` | keeps `in_ready` high after `in_last` and takes the next stream's first word |
| `p-trail-ok` | ignores bytes after the end of the stream |
| `x-no-far` | no FAR check |
| `y-symbol-pos` | a failed 15-bit decode doesn't count its 15 bits in `done_pos` |

The held-back ones are spread over the whole spec: both wrappers and their header fields, stored, fixed and dynamic blocks, the code validity rules, length and distance decoding, the history window, output beats, both checksums, the status and position rules, and back-to-back streams.

To run the visible checks, build the image from `environment/Dockerfile` and run `./tests/run.sh visible ./starter` from the task root inside it. `tests/visible/bin/ref CASE_FILE` runs one case on the correct design. All simulators use the same harness, so timing and checks are identical; only the design differs.

Where this spec and the RFCs disagree, this spec wins. That matters for which Huffman codes are valid, how decoding fails and where each error is reported. zlib and other libraries behave differently in several of those cases.

## Clocking and terms

Everything is synchronous to the rising edge of `clk`. Inputs are sampled at a rising edge (an "edge"). "The cycle that ends at edge k" is the time between edge k-1 and edge k. On an interface with a valid and a ready, a transfer (handshake) happens at an edge where both are high. Edges are numbered from 1.

`rst` is synchronous and active high. It is high for edges 1 to 4 and never again. During reset the other inputs are idle and the outputs are ignored.

All multi-byte values on the ports are little-endian: byte i of a word is bits `8i+7..8i`.

## Ports

| Port | Dir | Meaning |
| --- | --- | --- |
| `in_valid`, `in_ready` | in, out | input handshake |
| `in_data[31:0]` | in | up to 4 stream bytes, the first in bits 7..0 |
| `in_nb[1:0]` | in | number of valid bytes in the word minus 1; less than 3 only on the last word of a stream |
| `in_last` | in | the last word of the stream |
| `in_mode[1:0]` | in | 0 raw DEFLATE, 1 zlib, 2 gzip; the same for every word of a stream (3 never occurs) |
| `out_valid`, `out_ready` | out, in | output handshake |
| `out_data[31:0]` | out | output bytes, the first in bits 7..0 |
| `out_nb[1:0]` | out | number of valid bytes in the beat minus 1 |
| `out_last` | out | the beat holds the stream's last output byte |
| `done_valid`, `done_ready` | out, in | per-stream result handshake |
| `done_status[3:0]` | out | status code (see Status) |
| `done_len[31:0]` | out | number of output bytes of the stream (mod 2^32) |
| `done_pos[31:0]` | out | input position (see Status) |
| `win_*` | | history window RAM (see Window RAM) |

## Streams

A test is a sequence of streams. Each stream is a sequence of input words ending with one that has `in_last` high; only that word can have fewer than 4 bytes, and every stream has at least one byte. Its bytes are the stream's input.

For each stream the engine:

1. accepts every input word of the stream, through the one with `in_last`, even when it stops decoding early;
2. delivers the stream's output bytes in order (see Output);
3. then completes exactly one done handshake for it.

The engine must not accept a word of the next stream before the done handshake of the current one. The harness may offer that word early, so `in_ready` must be low from the `in_last` handshake until after the done handshake. The output beats of a stream all come before its done handshake, and the done handshake comes after its `in_last` handshake. `done_valid` and the done fields, once raised, stay unchanged until the handshake.

Nothing carries over from one stream to the next: each stream starts with an empty history, and a back-reference into an earlier stream is an error (FAR).

## Output

The output of a stream is a sequence of bytes (see Status for exactly which bytes). It goes out in beats of 4 bytes. Only the stream's last beat may hold fewer: it has `out_last` high and holds 1 to 4 bytes. A stream with no output bytes has no beats at all. Every beat that doesn't have `out_last` high holds exactly 4 bytes, so the engine may only send a full beat without `out_last` when it knows at least one more output byte will follow.

Once `out_valid` is high it stays high with `out_data`, `out_nb` and `out_last` unchanged until the handshake. Bytes of `out_data` beyond `out_nb` are ignored.

## Decoding

The engine decodes raw DEFLATE as RFC 1951 defines it, with the changes and precisions in this section. Bits are taken from each input byte starting at the least significant bit. Fixed-width fields (block header bits, stored lengths, HLIT, HDIST, HCLEN, code-length code lengths, extra bits) are read least significant bit first. Huffman codes are read most significant bit first.

### Blocks

A block starts with BFINAL (1 bit) and BTYPE (2 bits). BTYPE 0 is stored, 1 is fixed Huffman, 2 is dynamic Huffman, 3 is an error (BTYPE). After the block with BFINAL set, the DEFLATE data ends at the next byte boundary; the remaining bits of that byte are ignored, whatever they are.

Stored block: the rest of the current byte is skipped, then LEN (16 bits) and NLEN (16 bits) are read. If NLEN is not the ones' complement of LEN, the result is STORED. Otherwise the next LEN bytes are output as they are. LEN may be 0.

Fixed block: the codes of RFC 1951 section 3.2.6: literal/length symbols 0..287 and distance symbols 0..31, all with codes.

Dynamic block: HLIT (5 bits, 257 + value literal/length codes), HDIST (5 bits, 1 + value distance codes), HCLEN (4 bits, 4 + value code-length codes) are read. If HLIT is more than 286 or HDIST is more than 30, the result is COUNTS (checked after all 14 bits are read). Then HCLEN 3-bit lengths are read for the code-length symbols in the order 16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15; the others have length 0. If these lengths don't form a valid code (see Codes), the result is CLSET. Then HLIT + HDIST code lengths are decoded with that code: symbols 0..15 are a length; 16 repeats the previous length 3..6 times (2 extra bits); 17 gives 3..10 zeros (3 extra bits); 18 gives 11..138 zeros (7 extra bits). The previous length is the last one produced, whichever symbol produced it, and a repeat may run from the literal/length lengths into the distance lengths.
- A 16 before any length has been produced is REPEAT, detected right after its code, before its extra bits.
- A repeat that would produce more than HLIT + HDIST lengths in all is REPEAT, detected after its extra bits.

Then three checks, in this order, all after the last code length symbol (and its extra bits):
1. If symbol 256 (end of block) has length 0, the result is LENSET.
2. If the literal/length lengths don't form a valid code, the result is LENSET.
3. If the distance lengths don't form a valid code (the empty code is allowed here), the result is DISTSET.

In fixed and dynamic blocks, symbols are decoded with the literal/length code until symbol 256 ends the block:
- 0..255 output that byte.
- 257..285 give a length (RFC 1951 table, extra bits read right after the code; symbol 284 with extra value 31 gives length 258 and is valid), followed by a distance symbol decoded with the distance code and its extra bits.
- A literal/length symbol 286 or 287, or a distance symbol 30 or 31, is SYMBOL, detected right after its code, before any extra bits.
- A distance greater than the number of bytes the stream has output so far is FAR, detected after the distance's extra bits. Otherwise the copy outputs `length` bytes, each equal to the byte `distance` positions before it (so a copy may overlap the bytes it is producing).

### Codes

A code is given by a length (0..15) for each symbol; length 0 means the symbol has no code. Codes are assigned canonically as in RFC 1951 section 3.2.2. Let count[n] be the number of symbols with length n and walk n = 1..15 keeping left = 2 × left - count[n], starting from left = 1.

- If left is ever negative, the code is over-subscribed and invalid.
- If left is 0 at the end, the code is complete and valid.
- If left is positive at the end, the code is incomplete. An incomplete code is valid only when exactly one symbol has a nonzero length and that length is 1, or, for the distance code of a dynamic block only, when every length is 0. Every other incomplete code is invalid.

Decoding a symbol with a code reads bits one at a time. After reading n bits (n = 1..15), if they are the code of a symbol of length n, that symbol is decoded. If 15 bits have been read without a match, the result is SYMBOL, with those 15 bits consumed. This applies to all three kinds of code. A valid incomplete code can fail this way; for instance, a distance code with no lengths fails every time it's used, after 15 bits.

### Wrappers

zlib (`in_mode` 1): a 2-byte header CMF, FLG. If the low 4 bits of CMF aren't 8, its high 4 bits are more than 7, CMF × 256 + FLG isn't a multiple of 31, or FLG bit 5 (FDICT) is set, the result is HEADER, detected after both bytes. After the DEFLATE data, a 4-byte trailer holds the Adler-32 of the output, most significant byte first; if it differs, the result is CHECK, detected after all 4 bytes.

gzip (`in_mode` 2): a 10-byte fixed header ID1 ID2 CM FLG MTIME(4) XFL OS. If ID1 isn't 0x1f, ID2 isn't 0x8b, CM isn't 8, or any of FLG bits 7..5 is set, the result is HEADER, detected after all 10 bytes. Then, in this order, as FLG says:
- FEXTRA (bit 2): a 2-byte length XLEN, then XLEN bytes.
- FNAME (bit 3): bytes up to and including a zero byte.
- FCOMMENT (bit 4): the same.
- FHCRC (bit 1): 2 bytes, the low 16 bits of the CRC-32 of every header byte before them. If they differ, the result is HEADER, detected after both bytes.

FTEXT (bit 0), MTIME, XFL and OS are ignored. After the DEFLATE data, an 8-byte trailer: the CRC-32 of the output, then the output length mod 2^32, each least significant byte first. If either differs, the result is CHECK, detected after all 8 bytes.

CRC-32 and Adler-32 are the usual ones (as zlib's `crc32` and `adler32` compute them).

The stream ends after the trailer (zlib, gzip) or after the DEFLATE data (raw). If the stream has more bytes after that, the result is TRAIL.

## Status

`done_status` is the first of these to happen while reading the stream in order:

| Code | Name | Meaning |
| --- | --- | --- |
| 0 | OK | the whole stream is valid and has no extra bytes |
| 1 | TRUNCATED | the input ends before the bits an item needs |
| 2 | HEADER | zlib or gzip header error |
| 3 | BTYPE | block type 3 |
| 4 | STORED | NLEN doesn't match LEN |
| 5 | COUNTS | HLIT or HDIST too large |
| 6 | CLSET | invalid code-length code |
| 7 | LENSET | invalid literal/length code, or symbol 256 without a code |
| 8 | DISTSET | invalid distance code |
| 9 | REPEAT | code length repeat error |
| 10 | SYMBOL | invalid literal/length or distance symbol, or no code matched in 15 bits |
| 11 | FAR | distance beyond the stream's output |
| 12 | CHECK | trailer mismatch |
| 13 | TRAIL | bytes after the end of the stream |

TRUNCATED: each item is read whole. A field or a set of extra bits needs all of its bits; a gzip header byte needs all 8. A Huffman symbol needs only the bits read until it matches, or 15 bits for a SYMBOL failure. If the stream's bits run out before an item has what it needs, the result is TRUNCATED. So a stream that ends right after a symbol 286 code is SYMBOL, and one that ends inside a length's extra bits is TRUNCATED.

`done_pos`: let B be the number of stream bits consumed when the result is decided, counting the bits of the item that caused it exactly as described above (for SYMBOL from 15 failed bits, all 15). Then `done_pos` = ceil(B / 8). For OK it is the stream's length in bytes. For TRUNCATED it is also the stream's length. For TRAIL it is the length of the stream without the extra bytes. Skipped bits (to a byte boundary in stored blocks and after the final block) count as consumed.

The output of the stream is every byte produced before the result is decided:
- literals;
- stored bytes, one by one, including those of a stored block cut short by TRUNCATED;
- whole copies.

A copy whose length, distance or extra bits are cut short, or whose distance is FAR, produces nothing. With CHECK and TRAIL the output is the whole decoded data. `done_len` is the number of these bytes.

## Window RAM

The history window is an external RAM of 8192 32-bit words that the harness provides. It is only accessed through these ports:

| Port | Dir | Meaning |
| --- | --- | --- |
| `win_wr_en` | out | write at this edge |
| `win_wr_addr[12:0]` | out | word address A |
| `win_wr_data[63:0]` | out | bits 31..0 go to word A, bits 63..32 to word A+1 (mod 8192) |
| `win_wr_be[7:0]` | out | byte enables: bit i enables byte i of `win_wr_data` |
| `win_rd_en` | out | read at this edge |
| `win_rd_addr[12:0]` | out | word address A |
| `win_rd_data[63:0]` | in | in the cycle after a read edge: word A in bits 31..0, word A+1 (mod 8192) in bits 63..32 |

- A read returns the contents as they were before the same edge's write. Data written at edge k can be read at edge k+1 at the earliest and appears on `win_rd_data` in the cycle after that.
- `win_rd_data` holds the read data only in the one cycle after the read edge. In every other cycle it is random.
- The RAM's contents at the start of a test are random. They are not cleared between streams.

## Timing rules

| Event | Earliest | Latest |
| --- | --- | --- |
| First word of a stream accepted | the cycle after the previous stream's done handshake | — |
| `out_last` beat | — | before the done handshake |
| Done handshake | after the `in_last` handshake and the last output beat | — |

The harness drives `in_valid`, `out_ready` and `done_ready` randomly; an input word, once offered, stays offered with the same values until accepted.
