// The host packer builds this program for tools/build_data.py han.
#undef NDEBUG
#include "run.h"

int main(int argc, char** argv) {
  if (argc != 3) return 1;
  return fit(argv[1], argv[2], FitOptions{});
}
