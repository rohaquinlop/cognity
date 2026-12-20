// cognity: ignore
function ignoredAbove(a) {
  if (a) {
    return 1;
  }
}

function ignoredInline(a) { // complexipy: ignore
  if (a) {
    return 1;
  }
}

/* noqa: complexipy */
function ignoredBlock(a) {
  if (a) {
    return 1;
  }
}

const kept = (a) => {
  if (a) {
    return 1;
  }
};
