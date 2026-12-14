"""Split the release integration tests across two runners before xdist scheduling."""
import pytest


def pytest_addoption(parser):
    parser.addoption("--release-half", type=int, choices=(0, 1))


@pytest.hookimpl(trylast=True)
def pytest_collection_modifyitems(config, items):
    half = config.getoption("--release-half")
    if half is None:
        raise pytest.UsageError("choose --release-half=0 or 1")
    # Each worker sees the same ordered collection. Interleave related cases.
    config.hook.pytest_deselected(items=items[1 - half::2])
    items[:] = items[half::2]
