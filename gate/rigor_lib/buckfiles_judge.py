"""Judge of `buckfiles` (#359): the product's BUCK files as `assemble` copied them (buckfiles.walk_findings over the
product view), and the layout coverage rule (B14) over the head's tree listing from the git facts."""

import os

from rigor_lib import buckfiles, facts_third_party, gitfacts_data, paths, product_layout
from rigor_lib.findings import GateResult, finding
from rigor_lib.judge_io import REQUIRED

GATES = (buckfiles.GATE_ID,)
ROLES = {"view": REQUIRED, "plan": REQUIRED, "product": REQUIRED, "gitfacts": REQUIRED, "third_party": REQUIRED}


def _display(text):
    return text.encode("utf-8", "surrogateescape").decode("utf-8", "backslashreplace")


def layout_findings(product, gitfacts, view, product_paths):
    """The layout coverage rule (B14): product code the layout leaves out is a finding, not silence. `product` is
    product.toml, `gitfacts` the git facts (the head's tree listing), `product_paths` the files `assemble` copied into
    the view, whose BUCK files say which files the build names."""
    entries = [(paths.match_text(e.path), e.mode) for e in gitfacts_data.load(gitfacts).tree]
    buck_texts = []
    for path in product_paths:
        if product_layout.is_build_file(path):
            with open(os.path.join(view, path), "rb") as handle:
                buck_texts.append((path, handle.read().decode("utf-8", "replace")))
    return [finding(rule, path=_display(path), reason=reason)
            for rule, path, reason in product_layout.coverage_findings(product_layout.load_product(product), entries,
                                                                       buck_texts)]


def judge(manifest):
    view, third = manifest.path("view"), manifest.path("third_party")
    product_paths = manifest.data("plan")["product_paths"]
    lists = [facts_third_party.load_allowed_labels(os.path.join(third, name))
             for name in (facts_third_party.ALLOWED_FILE, facts_third_party.TEST_ALLOWED_FILE)]
    found = buckfiles.walk_findings(view, *lists)
    found += layout_findings(manifest.path("product"), manifest.path("gitfacts"), view, product_paths)
    return GateResult(buckfiles.GATE_ID, found, {"files": len(product_paths)})
