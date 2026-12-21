// Declaration stub for tools/test/build_matrix.py (compiles, never links). Declare what the SDK uses.
#pragma once

#include <stdint.h>
#include "Printable.h"
#include "WString.h"
class IPAddress : public Printable {
 public:
  IPAddress();
  IPAddress(uint8_t a, uint8_t b, uint8_t c, uint8_t d);
  explicit IPAddress(uint32_t address);
  bool fromString(const char *address);
  operator uint32_t() const;
  String toString() const;
  size_t printTo(Print &p) const override;
};
