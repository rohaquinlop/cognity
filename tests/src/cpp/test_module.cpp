struct S {
#ifdef ENABLE
  int m(int y = a ? b : c) {
    if (y) {
      return 1;
    }
    return 0;
  }
#endif
};

int g = a && b;

if (a && b) {
  int y = c ? d : e;
}
