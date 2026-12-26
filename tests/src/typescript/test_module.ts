function f(@dec(a ? b : c) x: number) {
  if (x) {
    return 1;
  }
}

class C {
  @dec(d ? e : f)
  m(x: number = g ? h : i) {
    if (x) {
      return 1;
    }
  }
  h: number = j && k;
}
