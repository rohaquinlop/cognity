#include "test_harness.h"

std::vector<std::pair<std::string, unsigned int>> recursion_cases() {
  return {
    {R"py(def f(n):
    [x for x in n for y in (f := n)]
    return f(n)
)py",
     0},
    {R"py(def g(n):
    return [y for x in n for y in (z := g(x))] + z
)py",
     1},
    {R"py(def g():
    return f()
def f():
    def g():
        return 1
    return g()
)py",
     0},
    {R"py(if X:
    def f():
        return 1
else:
    def f():
        return g()
def g():
    return f()
)py",
     2},
    {R"py(if X:
    class C:
        def m(self):
            return self.m()
else:
    class C:
        def m(self):
            return 1
)py",
     1},
    {R"py(def helper():
    return 0
def f():
    def helper():
        return 1
    class C:
        def m(self):
            return helper()
    return C
)py",
     0},
    {R"py(def f(n):
    return lambda k: f(k)
)py",
     1},
    {R"py(def f(n):
    return lambda k=f(n): k
)py",
     1},
    {R"py(def f(n):
    def inner(x=f(n)):
        return x
    return inner
)py",
     1},
    {R"py(def f(n):
    @f(n)
    def inner():
        pass
    return inner
)py",
     1},
    {R"py(def f(n):
    class K(f(n)):
        pass
    return K
)py",
     1},
    {R"py(def f(n):
    class K: x = f(n)
    return K
)py",
     1},
    {R"py(def f(n):
    return [f(x) for x in range(n)]
)py",
     1},
    {R"py(def f(n):
    return [x for f in f(n)]
)py",
     1},
    {R"py(def f(n):
    return lambda f: f()
)py",
     0},
    {R"py(def f(n):
    return lambda *f: f()
)py",
     0},
    {R"py(def f(n):
    @f
    def inner():
        pass
    return inner
)py",
     0},
    {R"py(class C:
    def m(self):
        return lambda self: self.m()
)py",
     0},
    {R"py(def f(n):
    def inner():
        return f(n)
    return lambda inner: inner()
)py",
     0},
    {R"py(def f(fs):
    return [f(x) for f in fs]
)py",
     0},
    {R"py(def f(fs):
    return {k: f() for k, f in fs}
)py",
     0},
    {R"py(def f(n):
    class K[f](f()):
        pass
    return K
)py",
     0},
    {R"py(def T(n):
    class Box[T]:
        def m(self):
            return T(self)
    return Box.m(None)
)py",
     0},
    {R"py(def g():
    return f()
def f[g]():
    return g()
)py",
     0},
    {R"py(def other():
    return 1
def f():
    other()
    return f()
)py",
     1},
    {R"py(def g():
    return f()
def f():
    class g:
        pass
    return g()
)py",
     0},
    {R"py(def g():
    return f()
def f():
    from m import g
    return g()
)py",
     0},
    {R"py(import a.g as g
def h():
    return g()
def g():
    return h()
)py",
     2},
    {R"py(class K:
    @staticmethod
    def s(n):
        return K.s(n - 1)
class Box[K]:
    item: K
)py",
     1},
    {R"py(class K:
    @staticmethod
    def s(n):
        return K.s(n - 1)
def f():
    global K
)py",
     1},
    {R"py(class K:
    @staticmethod
    def s(n):
        return K.s(n - 1)
class O:
    global K
)py",
     1},
    {R"py(class K:
    @staticmethod
    def s(n):
        return K.s(n - 1)
xs = [K for K in range(3)]
)py",
     1},
    {R"py(class K:
    @staticmethod
    def s(n):
        return K.s(n - 1)
xs = {K: v for K, *v in []}
)py",
     1},
    {R"py(class K:
    @staticmethod
    def s(n):
        return K.s(n - 1)
def f():
    K = 1
    def g():
        nonlocal K
        K = 2
)py",
     1},
    {R"py(class K:
    @staticmethod
    def s(n):
        return K.s(n - 1)
)py",
     1},
    {R"py(class K:
    @classmethod
    def s(cls, n):
        return K.s(n - 1)
)py",
     1},
    {R"py(class K:
    def s(self, n):
        return K.s(self, n - 1)
)py",
     1},
    {R"py(def f():
    class K:
        @staticmethod
        def s(n):
            return K.s(n - 1)
    return K
)py",
     1},
    {R"py(class O:
    from m import K
class K:
    @staticmethod
    def s(n):
        return K.s(n - 1)
)py",
     1},
    {R"py(class K:
    @staticmethod
    def s(n):
        return K.s(n - 1)
class K:
    pass
)py",
     0},
    {R"py(class K:
    @staticmethod
    def s(n):
        return K.s(n - 1)
K = object()
)py",
     0},
    {R"py(class K:
    @staticmethod
    def s(n):
        return K.s(n - 1)
from m import K
)py",
     0},
    {R"py(class K:
    @staticmethod
    def s(n):
        return K.s(n - 1)
def K():
    pass
)py",
     0},
    {R"py(class K:
    @staticmethod
    def s(n):
        return K.s(n - 1)
for K in []:
    pass
)py",
     0},
    {R"py(class K:
    @staticmethod
    def s(n):
        return K.s(n - 1)
class O:
    global K
    K = 1
)py",
     0},
    {R"py(class K:
    @staticmethod
    def s(n):
        return K.s(n - 1)
from m import *
)py",
     0},
    {R"py(class K:
    @staticmethod
    def s(n):
        return K.s(n - 1)
with open(p) as K:
    pass
)py",
     0},
    {R"py(class K:
    @staticmethod
    def s(n):
        return K.s(n - 1)
del K
)py",
     0},
    {R"py(class K:
    @staticmethod
    def s(n):
        return K.s(n - 1)
K += 1
)py",
     0},
    {R"py(class K:
    @staticmethod
    def s(n):
        return K.s(n - 1)
type K = int
)py",
     0},
    {R"py(class K:
    @staticmethod
    def s(n):
        return K.s(n - 1)
K: int = 1
)py",
     0},
    {R"py(class K:
    @staticmethod
    def s(n):
        return K.s(n - 1)
xs = [(K := x) for x in []]
)py",
     0},
    {R"py(class K:
    @staticmethod
    def s(n):
        return K.s(n - 1)
def f():
    global K
    import K
)py",
     0},
    {R"py(class K:
    @staticmethod
    def s(n):
        return K.s(n - 1)
def f():
    global K
    def K():
        pass
)py",
     0},
    {R"py(class K:
    @staticmethod
    def s(n):
        return K.s(n - 1)
try:
    pass
except E as K:
    pass
)py",
     0},
    {R"py(class K:
    @staticmethod
    def s(n):
        return K.s(n - 1)
match x:
    case [P(a=(1 | {**K}))]:
        pass
)py",
     0},
    {R"py(class K:
    @staticmethod
    def s(n):
        return K.s(n - 1)
def f():
    global K
    K = 1
)py",
     0},
    {R"py(class K:
    @staticmethod
    def s(K):
        return K.s(1)
)py",
     0},
    {R"py(class K:
    @staticmethod
    def s(n):
        K = n
        return K.s(1)
)py",
     0},
    {R"py(class K:
    @staticmethod
    def s(ks):
        return [K.s(x) for K in ks]
)py",
     0},
    {R"py(class K:
    @staticmethod
    def s(n):
        class C:
            K = 1
            x = K.s(n)
        return n
)py",
     0},
    {R"py(class K:
    @staticmethod
    def s(n):
        class C:
            def K(self):
                pass
            x = K.s(n)
        return n
)py",
     0},
    {R"py(class K:
    @staticmethod
    def s(n):
        class C:
            import K
            x = K.s(n)
        return n
)py",
     0},
    {R"py(class K:
    @staticmethod
    def s(n):
        def g(x=(K := 1)):
            pass
        return K.s(n - 1)
)py",
     0},
    {R"py(class K:
    @staticmethod
    def s(n):
        f = lambda x=(K := 1): x
        return K.s(n - 1)
)py",
     0},
    {R"py(class K:
    @staticmethod
    def s(n):
        class C((K := object)):
            pass
        return K.s(n - 1)
)py",
     0},
    {R"py(def f():
    class K:
        @staticmethod
        def s(n):
            return K.s(n - 1)
    def g():
        nonlocal K
        K = 1
)py",
     0},
    {R"py(class K:
    @staticmethod
    def t(n):
        return K.s(n)
)py",
     0},
    {R"py(class K:
    @staticmethod
    def s[K](n):
        return K.s(n - 1)
)py",
     0},
    {R"py(class K:
    @staticmethod
    def s(n):
        return C.s(n)
class C[K]:
    @staticmethod
    def s(n):
        return K.s(n - 1)
)py",
     0},
    {R"py(class O:
    class K:
        @staticmethod
        def s(n):
            return K.s(n - 1)
)py",
     0},
    {R"py(K = None
class K:
    @staticmethod
    def s(n):
        return K.s(n - 1)
)py",
     1},
    {R"py(from m import K
class K:
    @staticmethod
    def s(n):
        return K.s(n - 1)
)py",
     1},
    {R"py(def K():
    pass
class K:
    @staticmethod
    def s(n):
        return K.s(n - 1)
)py",
     1},
    {R"py(for K in []:
    pass
class K:
    @staticmethod
    def s(n):
        return K.s(n - 1)
)py",
     1},
    {R"py(if c:
    K = None
else:
    class K:
        @staticmethod
        def s(n):
            return K.s(n - 1)
)py",
     1},
    {R"py(for x in xs:
    K = None
    class K:
        @staticmethod
        def s(n):
            return K.s(n - 1)
)py",
     1},
    {R"py(K = None
class K:
    @staticmethod
    def s(n):
        return K.s(n - 1)
K = None
)py",
     0},
    {R"py(from m import *
class K:
    @staticmethod
    def s(n):
        return K.s(n - 1)
)py",
     0},
    {R"py(for x in xs:
    class K:
        @staticmethod
        def s(n):
            return K.s(n - 1)
    K = None
)py",
     0},
    {R"py(K = None
class K:
    @staticmethod
    def s(n):
        return K.s(n - 1)
class K:
    pass
)py",
     0},
    {R"py(def f():
    K = None
    class K:
        x = K.s(1)
        @staticmethod
        def s(n):
            return f()
)py",
     0},
    {R"py(def f():
    class K:
        x = K.s(1)
        @staticmethod
        def s(n):
            return f()
)py",
     0},
    {R"py(def f():
    K = None
    @d(K.s(1))
    class K:
        @staticmethod
        def s(n):
            return f()
)py",
     0},
    {R"py(def f():
    K = None
    class K(K.s(1)):
        @staticmethod
        def s(n):
            return f()
)py",
     0},
    {R"py(def f():
    K = None
    class K:
        class C:
            x = K.s(1)
        @staticmethod
        def s(n):
            return f()
)py",
     0},
    {R"py(def f():
    K = None
    class K:
        x = [K.s(i) for i in r]
        @staticmethod
        def s(n):
            return f()
)py",
     0},
    {R"py(def f():
    class K:
        g = lambda: K.s(1)
        @staticmethod
        def s(n):
            return f()
    return K
)py",
     2},
    {R"py(class C:
    @staticmethod
    def m():
        return f()
def f():
    class K:
        class C:
            x = C.m()
)py",
     2},
    {R"py(class C:
    @staticmethod
    def m():
        return f()
def f():
    class K:
        class C(C.m()):
            pass
)py",
     2},
    {R"py(def f(n):
    class C:
        x = f(n)
        f = 1
    return C
)py",
     1},
    {R"py(def f(n):
    class C:
        f = 1
        x = f(n)
    return C
)py",
     0},
    {R"py(def f(n):
    class C:
        f = f(n)
    return C
)py",
     1},
    {R"py(def f(n):
    class C:
        if n:
            f = 1
        x = f(n)
    return C
)py",
     1},
    {R"py(def f(n):
    class C:
        f = 1
        del f
        x = f(n)
    return C
)py",
     1},
    {R"py(def outer():
    def f(n):
        class C:
            x = f(n)
            f = 1
        return C
    return f
)py",
     0},
    {R"py(def f(n):
    class C:
        def g(x):
            return f(x)
        y = g(n)
    return C
)py",
     2},
    {R"py(def f(f):
    return f()
)py",
     0},
    {R"py(def g(n):
    g = n
    return g()
)py",
     0},
    {R"py(def f(n):
    if (f := n):
        return f()
)py",
     1},
    {R"py(def f(n):
    for f in n:
        f()
)py",
     1},
    {R"py(def f(n):
    with n as f:
        return f()
)py",
     0},
    {R"py(def f(n):
    try:
        pass
    except E as f:
        f()
)py",
     1},
    {R"py(def f(n):
    match n:
        case [f]:
            f()
)py",
     1},
    {R"py(def f(n):
    del f
    return f()
)py",
     0},
    {R"py(def f(n):
    type f = int
    return f()
)py",
     0},
    {R"py(def f(n):
    import f
    return f()
)py",
     0},
    {R"py(def f(n):
    f += 1
    return f()
)py",
     0},
    {R"py(def f(n):
    f: int = n
    return f()
)py",
     0},
    {R"py(def f(n):
    f: int
    return f()
)py",
     0},
    {R"py(def f(n):
    class f:
        pass
    return f()
)py",
     0},
    {R"py(def f(n):
    def outer(f):
        def g(m):
            return f(m)
        return g(f)
    return outer(n)
)py",
     0},
    {R"py(def f(n):
    return f()
f = wrap(f)
)py",
     0},
    {R"py(def f(n):
    return f()
for f in []:
    pass
)py",
     0},
    {R"py(def f(n):
    return f()
def h():
    global f
    f = 1
)py",
     0},
    {R"py(def outer():
    def f(n):
        return f()
    def h():
        nonlocal f
        f = 1
    return f
)py",
     0},
    {R"py(def outer():
    def f(n):
        return f()
    f = wrap(f)
    return f
)py",
     0},
    {R"py(def f(n):
    return f()
class f:
    pass
)py",
     0},
    {R"py(if X:
    def f(n):
        return f()
else:
    pass
f = 1
)py",
     0},
    {R"py(try:
    def f(n):
        return f()
    g()
except E:
    f = 1
)py",
     0},
    {R"py(for x in xs:
    def f(n):
        return f()
else:
    f = 1
)py",
     0},
    {R"py(def g():
    return f()
def f():
    g = 1
    return g()
)py",
     0},
    {R"py(def g():
    return f()
def f():
    def h():
        return g()
    g = 1
    return h()
)py",
     0},
    {R"py(f = 1
def f(n):
    return f()
)py",
     1},
    {R"py(from m import f
def f(n):
    return f()
)py",
     1},
    {R"py(def f(n):
    return f()
f.cache = {}
)py",
     1},
    {R"py(@d(f := 1)
def f(n):
    return f()
)py",
     1},
    {R"py(def outer(f):
    def f(n):
        return f()
    return f
)py",
     1},
    {R"py(if X:
    f = 1
    def f(n):
        return f()
)py",
     1},
    {R"py(class f:
    pass
def f(n):
    return f()
)py",
     1},
    {R"py(def f(n=(f := 1)):
    return f()
)py",
     1},
    {R"py(try:
    f = 1
except E:
    def f(n):
        return f()
)py",
     1},
    {R"py(for x in xs:
    f = 1
else:
    def f(n):
        return f()
)py",
     1},
    {R"py(for x in (f := xs):
    def f(n):
        return f()
)py",
     1},
    {R"py(while (f := X):
    pass
else:
    def f(n):
        return f()
)py",
     1},
    {R"py(def h():
    global g
    return g
def f(n):
    return f()
)py",
     1},
    {R"py(def f(n):
    return f(n)
f = 1
def f(n):
    return f(n)
)py",
     1},
    {R"py(for x in xs:
    f = 1
    def f(n):
        return f()
)py",
     1},
    {R"py(for f in xs:
    def f(n):
        return f()
)py",
     1},
    {R"py(for x in xs:
    f = 1
    for y in ys:
        break
    def f(n):
        return f()
)py",
     1},
    {R"py(for x in xs:
    if c:
        f = 1
        def f(n):
            return f()
)py",
     1},
    {R"py(def f(n):
    return f()
f: int
)py",
     1},
    {R"py(def outer():
    def f(n):
        return f()
    f: int
    return f
)py",
     1},
    {R"py(for x in xs:
    K = None
    if c:
        break
    class K:
        @staticmethod
        def s(n):
            return K.s(n - 1)
)py",
     0},
    {R"py(while X:
    if Y:
        f = 1
    else:
        def f(n):
            return f()
)py",
     0},
    {R"py(for x in xs:
    f = 1
    if c:
        break
    def f(n):
        return f()
)py",
     0},
    {R"py(for x in xs:
    f = 1
    if c:
        continue
    def f(n):
        return f()
)py",
     0},
    {R"py(for x in xs:
    f = 1
    if c:
        def f(n):
            return f()
)py",
     0},
    {R"py(try:
    for x in xs:
        f = 1
        g()
        def f(n):
            return f()
except E:
    pass
)py",
     0},
    {R"py(with m:
    for x in xs:
        f = 1
        def f(n):
            return f()
)py",
     0},
    {R"py(for x in xs:
    try:
        f = 1
        def f(n):
            return f()
    except E:
        pass
)py",
     0},
    {R"py(while (f := g()):
    def f(n):
        return f()
)py",
     0},
    {R"py(if X:
    def f(n):
        return f()
elif (f := Y):
    pass
else:
    f = 1
)py",
     1},
    {R"py(match x:
    case 1:
        def f(n):
            return f()
    case f:
        pass
)py",
     1},
    {R"py(try:
    def f(n):
        return f()
except E:
    f = 1
)py",
     1},
    {R"py(for f in xs:
    def f(n):
        return f()
)py",
     1},
    {R"py(for f in xs:
    if c:
        break
    def f(n):
        return f()
)py",
     0},
    {R"py(for x in xs:
    f = 1
    match x:
        case 1:
            def f(n):
                return f()
)py",
     0},
    {R"py(for x in xs:
    match x:
        case 1:
            f = 1
            def f(n):
                return f()
)py",
     1},
    {R"py(for x in xs:
    f = 1
    for y in ys:
        break
    def f(n):
        return f()
)py",
     1},
    {R"py(try:
    def f(n):
        return f()
    g()
except E:
    f = 1
)py",
     0},
    {R"py(if X:
    class K:
        @staticmethod
        def s(n):
            return K.s(n - 1)
else:
    K = None
)py",
     1},
    {R"py(for x in xs:
    if a:
        def f(n):
            return f()
    elif (f := b):
        pass
)py",
     0},
    {R"py(class C:
    for x in xs:
        f = 1
        def f(self):
            return f()
)py",
     0},
    {R"py(def outer():
    class C:
        if a:
            f = 1
        else:
            def f(self):
                return f()
)py",
     2},
  };
}

std::vector<std::tuple<std::string, Language, unsigned int>>
c_recursion_cases() {
  return {
    {R"src(int f(int n) {
  {
    int f = 1;
  }
  return f(n - 1);
}
)src",
     Language::C, 1},
    {R"src(int f(int n) {
  int r = f(n - 1);
  int f = 0;
  return r + f;
}
)src",
     Language::C, 1},
    {R"src(int f(int n) {
  int f = 0;
  {
    return f(n);
  }
}
)src",
     Language::C, 0},
    {R"src(int f(int n) {
  for (int f = 0; f < n; f++) {
    f(1);
  }
  return 0;
}
)src",
     Language::C, 1},
    {R"src(int f(int n) {
  for (int f = 0; f < n; f++) {
  }
  return f(n - 1);
}
)src",
     Language::C, 2},
    {R"src(int f(int n) {
  int f = f(1);
  return f;
}
)src",
     Language::C, 0},
    {R"src(#ifdef X
int f(int n) { return n; }
#else
int f(double x) { return f(1); }
#endif
)src",
     Language::C, 5},
    {R"src(int f(int f) { return f(1); }
)src",
     Language::C, 0},
    {R"src(int f(int n) {
  auto g = [](auto f) { return f(1); };
  return g(n);
}
)src",
     Language::Cpp, 0},
    {R"src(int f(int n) {
  auto g = []() { int f = 0; return f; };
  return f(n - 1) + g();
}
)src",
     Language::Cpp, 1},
    {R"src(int f(int n) {
  if (int f = n) {
    return f;
  } else {
    return f(1);
  }
}
)src",
     Language::Cpp, 2},
    {R"src(int f(int n) { return n; }
int f(double x) { return f(1); }
)src",
     Language::Cpp, 0},
    {R"src(int f(int n) { return n; }
int f(double x) { return f(1.0); }
)src",
     Language::Cpp, 1},
    {R"src(int f(int n) { return n; }
int f(double x) { return f(-1); }
)src",
     Language::Cpp, 0},
    {R"src(int f(int a, double b) { return a; }
int f(double a, int b) {
  int x = 0;
  return f(1, x);
}
)src",
     Language::Cpp, 1},
    {R"src(long f(long n) { return n; }
template <class T>
T f(T x) {
  return f(1);
}
)src",
     Language::Cpp, 1},
    {R"src(int f(int g(int)) { return 0; }
int f(double x) { return f(1); }
)src",
     Language::Cpp, 1},
    {R"src(int f(int n) { return n; }
int f(double x) { return f(- 1); }
)src",
     Language::Cpp, 0},
    {R"src(int f(int g(int f)) { return f(1); }
)src",
     Language::Cpp, 1},
    {R"src(int f(int n) {
  int (*fp)(int f) = 0;
  return f(n - 1);
}
)src",
     Language::C, 1},
  };
}

std::vector<std::pair<std::string, unsigned int>> rust_recursion_cases() {
  return {
    {R"rs(fn f(n: i32) -> i32 {
  f(n - 1)
}
)rs",
     1},
    {R"rs(fn a() { b(); }
fn b() { a(); }
)rs",
     2},
    {R"rs(struct S;
impl S { fn m(&self) { self.m(); } }
)rs",
     1},
    {R"rs(struct T;
impl T { fn m() { Self::m(); } }
)rs",
     1},
    {R"rs(struct U;
impl U { fn m() { U::m(); } }
)rs",
     1},
    {R"rs(fn f(f: i32) { f(); }
)rs",
     0},
    {R"rs(fn f() { let f = 1; f(); }
)rs",
     0},
    {R"rs(fn f() { let f = f(1); }
)rs",
     1},
    {R"rs(fn f() { { let f = 1; } f(); }
)rs",
     1},
    {R"rs(struct A; struct B;
impl A { fn a(&self) { self.b(); } }
impl B { fn b(&self) { self.b(); } }
)rs",
     1},
    {R"rs(trait T { fn d() { Self::d(); } }
)rs",
     1},
    {R"rs(fn f() { let g = || f(); g(); }
)rs",
     1},
    {R"rs(fn f() { fn inner() { inner(); } inner(); }
)rs",
     1},
    {R"rs(mod m { fn x() { x(); } }
)rs",
     1},
    {R"rs(struct S; trait A { fn m(&self); } trait B { fn m(&self); }
impl A for S { fn m(&self) {} }
impl B for S { fn m(&self) { self.m(); } }
)rs",
     0},
  };
}
