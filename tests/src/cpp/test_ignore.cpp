// cognity: ignore
int ignored(int a) {
  if (a) {
    return 1;
  }
  return 0;
}

struct S {
  // noqa: complexipy
  int m(int a) {
    if (a) {
      return 1;
    }
    return 0;
  }

  int k(int a) {
    if (a) {
      return 1;
    }
    return 0;
  }
};
