int r_if(int a) {
  if (a) {
    return 1;
  }
  return 0;
}

int r_else_if(int a, int b) {
  if (a) {
    return 1;
  } else if (b) {
    return 2;
  }
  return 0;
}

int r_else(int a) {
  if (a) {
    return 1;
  } else {
    return 2;
  }
}

int r_nest_in_else(int a, int b) {
  if (a) {
    return 1;
  } else {
    if (b) {
      return 2;
    }
  }
  return 0;
}

int r_for(int n) {
  for (int i = 0; i < n; i++) {
    if (i) {
      return i;
    }
  }
  return 0;
}

void r_while(int a) {
  while (a) {
    a--;
  }
}

void r_do_while(int a) {
  do {
    a--;
  } while (a);
}

int r_case_bool(int a) {
  switch (a) {
    case 1 && 2:
      return 1;
  }
  return 0;
}

int r_switch(int a) {
  switch (a) {
    case 1:
      if (a) {
        return 1;
      }
      break;
    default:
      return 0;
  }
  return 0;
}

int r_ternary(int a) {
  return a ? 1 : 2;
}

int r_ternary_nested(int a, int b) {
  return a ? (b ? 1 : 2) : 3;
}

int r_bool_seq(int a, int b, int c, int d) {
  return a && b && c || d;
}

int r_not(int a, int b) {
  return !(a && b);
}

int r_recursion(int n) {
  return r_recursion(n - 1);
}

void r_break_continue(int n) {
  for (int i = 0; i < n; i++) {
    if (i) {
      continue;
    }
    break;
  }
}

int r_labeled_while(int x) {
start:
  while (x) {
    x--;
  }
  return 0;
}

int r_bool_in_declaration(int a, int b) {
  int x = a && b;
  return x;
}

void r_goto(int x) {
  if (x) {
    goto end;
  }
  x++;
end:
  return;
}

int r_ifdef(int x) {
#ifdef DEBUG
  if (x) {
    return 1;
  }
#endif
  return 0;
}

int r_if_else_directive(int x) {
#if defined(A)
  if (x) {
    return 1;
  }
#else
  while (x) {
    x--;
  }
#endif
  return 0;
}

int r_elif_bool(int x) {
#if A && B
  if (x) {
    return 1;
  }
#elif C
  if (x) {
    return 2;
  }
#endif
  return 0;
}

int r_if_directive_bool(int x) {
#if (A && B) || C
  if (x) {
    return 1;
  }
#endif
  return 0;
}

int r_elifdef(int x) {
#ifdef A
  if (x) {
    return 1;
  }
#elifdef B
  if (x) {
    return 2;
  }
#endif
  return 0;
}

void r_seh_except(int a) {
  __try {
    a = 1;
  } __except (1) {
    if (a) {
      a = 2;
    }
  }
}

void r_seh_finally(int a) {
  __try {
    if (a) {
      a = 1;
    }
  } __finally {
    if (a) {
      a = 2;
    }
  }
}

void r_seh_leave(int a) {
  __try {
    if (a) {
      __leave;
    }
  } __finally {
    a = 0;
  }
}

#if defined(COGNITY_PREPROC_FUNCTION)
int r_preproc_if_function(int x) {
  if (x) {
    return 1;
  }
  return 0;
}
#endif

#ifdef COGNITY_PREPROC_FUNCTION
int r_preproc_ifdef_function(int x) {
  if (x) {
    return 1;
  }
  return 0;
}
#endif

#if COGNITY_OUTER
#ifdef COGNITY_INNER
int r_preproc_nested_function(int x) {
  if (x) {
    return 1;
  }
  return 0;
}
#endif
#endif

#if COGNITY_BRANCH_A
int r_preproc_branch_a(int x) {
  if (x) {
    return 1;
  }
  return 0;
}
#elif COGNITY_BRANCH_B && COGNITY_BRANCH_C
int r_preproc_branch_b(int x) {
  if (x) {
    return 1;
  }
  return 0;
}
#else
int r_preproc_branch_else(int x) {
  if (x) {
    return 1;
  }
  return 0;
}
#endif

#if COGNITY_IF_ELSE
int r_preproc_if_with_else(int x) {
  if (x) {
    return 1;
  }
  return 0;
}
#else
#endif
