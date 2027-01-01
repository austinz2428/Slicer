// embed in.html out.h NAME: turns a file into a C++ byte array, so slicer.exe needs no other files beside it.
#include <cstdio>
int main(int argc, char** argv) {
  if (argc != 4) return 1;
  FILE *i = fopen(argv[1], "rb"), *o = fopen(argv[2], "wb");
  if (!i || !o) return 1;
  fprintf(o, "#pragma once\nstatic const unsigned char %s[] = {", argv[3]);
  int ch; for (long n = 0; (ch = fgetc(i)) != EOF; n++) fprintf(o, "%s%d,", n % 32 ? "" : "\n", ch);
  fprintf(o, "\n};\n");
  fclose(i); return fclose(o);
}
