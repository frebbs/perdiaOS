#!/usr/bin/env python3
"""tools/perdia-link.py: the serial link's command, "perdia-link run|put|get|shell"; tools/perdia_link.py does it all.

Job: the name to type. The code is in tools/perdia_link.py, whose name Python can import (a module name cannot have a
"-"), so scripts use it as a module and people type this.
"""

import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import perdia_link  # noqa: E402

sys.exit(perdia_link.main())
