# DynamicBitset (`dynamic_bitset.hpp`)

A resizable bit set stored in 64-bit words, for availability by day, scene sets
and conflict masks. Bit `i` is bit `i % 64` of word `i / 64`.

| Call | Meaning |
|------|---------|
| `DynamicBitset(size, value=false)`, `resize(n, value=false)` | `size` bits; growing fills new bits with `value`, shrinking drops bits for good |
| `set`, `reset`, `flip`, `test` (index) | single bits |
| `set_all`, `reset_all`, `flip_all` | the whole set |
| `&=`, `\|=`, `-=` and `&`, `\|`, `-` | AND, OR, AND-NOT (`-` is set difference: C++ has no AND-NOT operator) |
| `any`, `none`, `all`, `count` | tests and popcount |
| `for_each_set_bit(fn)` | calls `fn(index)` for each set bit in increasing order, using count-trailing-zeros |
| `==` | same size and same bits |

## Choices to know about

1. **The tail is always clear.** Bits at or beyond `size()` in the last word are
   0 after every mutator (`resize`, `flip_all`, `set_all` and construction mask
   them). That is what lets `==`, `count`, `any` and `all` work on whole words.
2. **Contract violations terminate.** An index `>= size()`, or a binary operation
   on bitsets of different sizes, calls `std::terminate` (errors.md rule 6). It
   never ignores the call, truncates or pads: a size mismatch is a bug in the caller.
3. **`all()` of an empty bitset is true** (vacuous, like `std::all_of`); `any()` is
   false and `none()` is true. Test `empty()` first when that matters.
4. **Shrinking then growing does not bring bits back.**
5. **No allocation outside construction and `resize`.** Every other call is
   `noexcept` and allocation-free.

Tests: `tests/engine/dynamic_bitset_test.cpp` compares every operation against
`std::vector<bool>` on fixed-seed random inputs at sizes around the word
boundaries (0, 1, 63, 64, 65, 127, 128, 129, 366, ...). Benchmarks:
`tests/bench/dynamic_bitset_bench.cpp` (AND and popcount at 366 and 10000 bits,
against `std::vector<bool>`).
