#pragma once
#include "ir.h"

// Backpatching 

inline LabelList makelist(QuadNo q) {
  return LabelList{ q };
}

inline LabelList merge(const LabelList& a, const LabelList& b) {
  LabelList out;
  out.reserve(a.size() + b.size());
  out.insert(out.end(), a.begin(), a.end());
  out.insert(out.end(), b.begin(), b.end());
  return out;
}

// Patch all incomplete jumps in 'lst' to target label.
void backpatch(const LabelList& lst, QuadNo target);
