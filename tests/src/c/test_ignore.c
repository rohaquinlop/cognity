/* cognity: ignore */
int ignored_above(int a) {
  if (a) {
    return 1;
  }
  return 0;
}

int ignored_inline(int a) { // complexipy: ignore
  if (a) {
    return 1;
  }
  return 0;
}

int kept(int a) {
  if (a) {
    return 1;
  }
  return 0;
}
