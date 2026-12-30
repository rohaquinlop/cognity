fn r_if(a: bool) -> i32 {
    if a {
        return 1;
    }
    0
}

fn r_else_if(a: bool, b: bool) -> i32 {
    if a {
        return 1;
    } else if b {
        return 2;
    }
    0
}

fn r_else(a: bool) -> i32 {
    if a {
        1
    } else {
        2
    }
}

fn r_nest_in_else(a: bool, b: bool) -> i32 {
    if a {
        return 1;
    } else {
        if b {
            return 2;
        }
    }
    0
}

fn r_for(n: i32) -> i32 {
    for i in 0..n {
        if i > 0 {
            return i;
        }
    }
    0
}

fn r_while(a: bool) {
    while a {
        a = false;
    }
}

fn r_loop() {
    loop {
        break;
    }
}

fn r_switch(v: i32) -> i32 {
    match v {
        1 => {
            if v > 2 {
                return 1;
            }
        }
        _ => return 0,
    }
}

fn r_if_expr(a: bool) -> i32 {
    if a {
        1
    } else {
        2
    }
}

fn r_if_expr_nested(a: bool, b: bool) -> i32 {
    if a {
        if b {
            1
        } else {
            2
        }
    } else {
        3
    }
}

fn r_bool_seq(a: bool, b: bool, c: bool, d: bool) -> bool {
    a && b && c || d
}

fn r_not(a: bool, b: bool) -> bool {
    !(a && b)
}

fn r_recursion(n: i32) -> i32 {
    r_recursion(n - 1)
}

fn r_break_continue(n: i32) {
    for i in 0..n {
        if i > 0 {
            continue;
        }
        break;
    }
}

fn r_labeled_break(a: bool) {
    'outer: loop {
        if a {
            break 'outer;
        }
    }
}

fn r_labeled_continue(a: bool) {
    'outer: loop {
        if a {
            continue 'outer;
        }
    }
}

fn r_labeled_block(a: bool) {
    'blk: {
        if a {
            break 'blk;
        }
    }
}

fn r_if_let_bool(v: Option<bool>, a: bool, b: bool) {
    if let Some(x) = v && a && b {
        let _ = x;
    }
}

fn r_if_let_chain_change(v: Option<bool>, a: bool, b: bool) {
    if let Some(x) = v && (a || b) {
        let _ = x;
    }
}

fn r_while_let(it: I) {
    while let Some(x) = it.next() {
        if x {
            return;
        }
    }
}

fn r_match_guard_bool(v: i32, a: bool, b: bool) -> i32 {
    match v {
        1 if a && b => 1,
        _ => 2,
    }
}

fn r_match_guard_chain(v: i32, a: bool, b: bool, c: bool) -> i32 {
    match v {
        1 if a && b || c => 1,
        _ => 2,
    }
}

fn r_match_value(v: i32) -> i32 {
    match v {
        _ => 1,
    }
}

fn r_let_else(v: Option<i32>) -> i32 {
    let Some(x) = v else {
        return 0;
    };
    x
}

fn r_let_else_nested(v: Option<i32>, a: bool) -> i32 {
    let Some(x) = v else {
        if a {
            return 1;
        }
        return 0;
    };
    x
}

fn r_closure_nesting(a: bool) -> i32 {
    let f = |x: i32| {
        if x > 0 {
            return 1;
        }
        0
    };
    f(1)
}

fn r_async_block_nesting(a: bool) {
    let f = async {
        if a {
            return;
        }
    };
}

fn r_unsafe_block_plain(a: bool) {
    unsafe {
        if a {
            return;
        }
    }
}

fn r_nested_function(a: bool) {
    fn inner() {
        if a {
            return;
        }
    }
    inner();
}

fn r_try_question() -> i32 {
    let x = foo()?;
    x
}

fn r_bool_in_declaration(a: bool, b: bool) -> bool {
    let x = a && b;
    x
}

async fn r_async_fn(a: bool) {
    if a {
        return;
    }
}

struct K;

impl K {
    fn m(&self) {
        if a {
            return;
        }
    }
}

trait T {
    fn d(&self) {
        if a {
            return;
        }
    }
}

struct S2;

trait U {
    fn u(&self);
}

impl U for S2 {
    fn u(&self) {
        if a {
            return;
        }
    }
}

mod mm {
    fn h() {
        if a {
            return;
        }
    }
}

struct G<T>;

impl<T> G<T> {
    fn g(&self) {
        if a {
            return;
        }
    }
}

fn r_gen_block_nesting(a: bool) {
    let f = gen {
        if a {
            return;
        }
    };
}

fn r_const_block_plain(a: bool) -> i32 {
    let x = const {
        if a {
            1
        } else {
            2
        }
    };
    x
}

fn r_try_block_plain(a: bool) -> i32 {
    let x = try {
        if a {
            1
        } else {
            2
        }
    };
    x
}

fn r_macro_zero(a: bool) {
    println!("{}", if a { 1 } else { 2 });
}
