class C {
  /* cognity: ignore */
  @dec
  m(a: number): number {
    if (a) {
      return 1;
    }
    return 0;
  }

  n(a: number): number {
    if (a) {
      return 1;
    }
    return 0;
  }
}

export function p(a: number): number { // noqa: complexipy
  if (a) {
    return 1;
  }
  return 0;
}
