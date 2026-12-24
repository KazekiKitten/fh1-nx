// FH1-nx: the code that runs, on 2 MB blocks (fh1_code_blocks.cpp).

#pragma once

#include <cstddef>

namespace fh1::code_blocks {

// What the start did, a line for the log.
const char* Note();

// The loader's copy of the moved code, plain heap memory from then on, if it holds `bytes`: to its one user, once.
// nullptr if nothing was moved.
void* TakeOldCopy(size_t bytes);

}  // namespace fh1::code_blocks
