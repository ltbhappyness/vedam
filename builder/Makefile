# Copyright (C) 2026 LTBH Vedam project
# SPDX-License-Identifier: AGPL-3.0-only
# A changed copy of Vedam is not called Vedam.
# An application that only calls Vedam keeps its own license. See LICENSE.

# Release builder. Host developers do not use these targets.
# They configure and build with cmake in the vedam directory.

TARGET ?=
CONFIG ?=

HERE := $(dir $(abspath $(lastword $(MAKEFILE_LIST))))

.PHONY: tc target install cbuild

tc:
	python3 $(HERE)build.py tc --target $(TARGET)

target:
	python3 $(HERE)build.py target --target $(TARGET) --config $(CONFIG)

install:
	python3 $(HERE)build.py install --target $(TARGET) --config $(CONFIG)

cbuild:
	python3 $(HERE)build.py cbuild --target $(TARGET) --config $(CONFIG)
