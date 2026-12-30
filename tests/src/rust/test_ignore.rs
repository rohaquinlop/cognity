// cognity: ignore
fn ignored_above(a: bool) {
    if a {
        return;
    }
}

fn ignored_inline(a: bool) { // complexipy: ignore
    if a {
        return;
    }
}

// cognity: ignore
#[allow(dead_code)]
fn ignored_attr(a: bool) {
    if a {
        return;
    }
}

fn kept(a: bool) {
    if a {
        return;
    }
}
