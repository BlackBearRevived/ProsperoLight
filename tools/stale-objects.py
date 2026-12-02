#!/usr/bin/env python3
# ps5-native-app-boilerplate / ProsperoLight - Which objects need compiling.
# Copyright (C) 2026 BlackBearReloaded
# SPDX-License-Identifier: GPL-3.0-or-later
"""Read "object<TAB>flags-key" lines on stdin and print the objects that are stale.

An object is up to date when it exists, was compiled with the same flags (its
.key file) and is newer than every file its dependency file (.d, written by
-MMD) names. Anything missing or unreadable makes it stale.
"""

import os
import sys

mtimes = {}


def mtime(path):
    if path not in mtimes:
        try:
            mtimes[path] = os.stat(path).st_mtime_ns
        except OSError:
            mtimes[path] = None
    return mtimes[path]


def dependencies(text):
    # "object: a.cpp b.hpp \" with escaped spaces; the first word is the target.
    words = text.replace("\\\n", " ").replace("\\ ", "\0").split()
    return [word.replace("\0", " ") for word in words[1:]]


def stale(obj, key):
    built = mtime(obj)
    if built is None:
        return True
    try:
        with open(obj + ".key", encoding="utf-8") as file:
            if file.read().strip() != key:
                return True
        with open(obj + ".d", encoding="utf-8") as file:
            inputs = dependencies(file.read())
    except OSError:
        return True
    if not inputs:
        return True
    for path in inputs:
        changed = mtime(path)
        if changed is None or changed > built:
            return True
    return False


def main():
    for line in sys.stdin:
        obj, _, key = line.rstrip("\n").partition("\t")
        if obj and stale(obj, key):
            print(obj)


if __name__ == "__main__":
    main()
