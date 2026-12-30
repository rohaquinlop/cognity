fn direct(n: i32) -> i32 {
    direct(n - 1)
}

fn a() {
    b();
}

fn b() {
    a();
}

struct S;

impl S {
    fn m(&self) {
        self.m();
    }
}

struct T;

impl T {
    fn m() {
        Self::m();
    }
}

struct U;

impl U {
    fn m() {
        U::m();
    }
}

struct V;

impl V {
    fn a(&self) {
        self.b();
    }

    fn b(&self) {
        self.a();
    }
}

fn shadow_param(f: i32) {
    f();
}

fn shadow_let() {
    let f = 1;
    f();
}

fn init_self(n: i32) {
    let init_self = init_self(1);
}

fn after_block() {
    {
        let after_block = 1;
    }
    after_block();
}

fn closure_call() {
    let g = || closure_call();
    g();
}

struct A;
struct B;

impl A {
    fn a(&self) {
        self.b();
    }
}

impl B {
    fn b(&self) {
        self.b();
    }
}

trait Tr {
    fn d() {
        Self::d();
    }
}

fn other() {
    external_fn();
}

mod m {
    fn x() {
        x();
    }
}
