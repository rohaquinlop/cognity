const G: bool = a && b;
static H: bool = c && d;

mod m {
    const M: bool = e && f;
}

struct S;

impl S {
    const C: i32 = if a { 1 } else { 2 };
}

enum E {
    A = if a { 1 } else { 2 },
    B,
}

fn g(a: bool) {
    if a {
        return;
    }
}
