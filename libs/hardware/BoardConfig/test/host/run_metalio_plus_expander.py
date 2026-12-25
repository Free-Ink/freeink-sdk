#!/usr/bin/env python3
"""Check that the Metalio E-Ink4-Plus's expander outputs survive a lost I2C reply.

Compiles setOutputs() from the production header against a simulated expander.
"""
from pathlib import Path
import os
import subprocess
import tempfile

HEADER = (Path(__file__).resolve().parents[2] / "include/MetalioEInk4PlusBoard.h").read_text()


def part(start, end):
    first = HEADER.index(start)
    return HEADER[first:HEADER.index(end, first)]


CODE = r"""
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <mutex>

static uint16_t latchValue = 0;
static std::mutex mutexValue;
static uint16_t& outputLatch() { return latchValue; }
static std::mutex& outputMutex() { return mutexValue; }

static uint16_t pins = 0;       // what the expander drives
static int writes = 0;
static bool reachesChip = true, replies = true;
static bool writeRegister(uint8_t reg, uint16_t value) {
  assert(reg == 2);
  ++writes;
  if (reachesChip) pins = value;
  return replies;
}
""" + part("inline bool setOutputs(", "inline bool setOutput(uint8_t") + r"""
int main() {
  assert(setOutputs(0x0F, 0x05) && pins == 0x05 && writes == 1);
  assert(setOutputs(0x0F, 0x05) && writes == 1);  // nothing to change: no bus traffic
  // A write that took effect but reported failure: the old levels must be
  // written again although the latch already holds them.
  replies = false;
  assert(!setOutputs(0x02, 0x02) && pins == 0x07);
  replies = true;
  assert(setOutputs(0x02, 0x00) && pins == 0x05 && writes == 3);
  assert(setOutputs(0x02, 0x00) && writes == 3);
  // A write that never arrived.
  replies = reachesChip = false;
  assert(!setOutputs(0x08, 0x08) && pins == 0x05);
  replies = reachesChip = true;
  assert(setOutputs(0x08, 0x08) && pins == 0x0D);
  // An output that could not be switched off goes off with the next write of another one.
  replies = false;
  assert(!setOutputs(0x08, 0x00) && pins == 0x05);
  replies = true;
  assert(setOutputs(0x10, 0x10) && pins == 0x15);
  std::puts("Metalio E-Ink4-Plus expander outputs passed");
}
"""

with tempfile.TemporaryDirectory(prefix="plus-expander-") as directory:
    program = Path(directory) / "test"
    (Path(directory) / "test.cpp").write_text(CODE)
    subprocess.run([os.environ.get("CXX", "c++"), "-std=c++17", "-Wall", "-Wextra", "-Werror",
                    str(program) + ".cpp", "-o", str(program)], check=True)
    subprocess.run([str(program)], check=True)
