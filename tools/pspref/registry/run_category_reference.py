from __future__ import annotations

import sys

from run_category_lifetime_reference import main


if __name__ == "__main__":
    if "--case" in sys.argv:
        raise SystemExit("--case is selected by run_category_lifetime_reference.py")
    sys.argv.extend(("--case", "open-category"))
    raise SystemExit(main())
