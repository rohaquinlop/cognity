#if   ! defined ( COGNITY_PREPROC_GUARD_CPP )
#define COGNITY_PREPROC_GUARD_CPP
int r_guarded_function(int x) {
  if (x) {
    return 1;
  }
  return 0;
}
#ifdef COGNITY_INNER_GUARD
int r_guarded_inner_function(int x) {
  if (x) {
    return 1;
  }
  return 0;
}
#endif
#endif
