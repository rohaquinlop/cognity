# cognity: ignore
def ignored_above(a):
    if a:
        return 1


def ignored_inline(a):  # complexipy: ignore
    if a:
        return 1


# noqa: complexipy
@deco
def ignored_decorated(
    a,
):
    if a:
        return 1


def kept(a):
    if a:
        return 1
