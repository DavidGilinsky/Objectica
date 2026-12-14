#!/usr/bin/env python3
# ---------------------------------------------------------------------------
# Author:        David Gilinsky
# File:          tests/check_function_comments.py
# Purpose:       Holds the source to the rule that every function has a
#                comment directly before it. Lists each function definition
#                that has none and fails when there is any.
# Created:       2026-12-14
# Last Modified: 2026-12-14
# Version:       0.3.0
# License:       GPL-3.0-or-later
# ---------------------------------------------------------------------------
#
# usage: check_function_comments.py <repository root>
#
# Reads every .cpp, .c, .hpp and .h file under src/, include/ and tests/.
# A definition is recognized by the project's layout: the function's name
# starts a line, with the return type on the line above, and a '{' alone on
# a line follows before any ';'. The comment must end on the line directly
# above the return type (or above a template or specifier line over it).
#
# Not seen, and so left to review: member functions defined inside a class
# body, whose names are indented, and declarations in headers.
import os
import re
import sys

NAME = re.compile(
    r'^(?:[A-Za-z_][\w:<>~]*::)?(~?[A-Za-z_]\w*|operator\S+)\s*\(')
NOT_FUNCTIONS = {'if', 'for', 'while', 'switch', 'return', 'sizeof',
                 'catch', 'defined'}
FOLDERS = ('src', 'include', 'tests')
ENDINGS = ('.cpp', '.c', '.hpp', '.h')


def source_files(root):
    """Every source file under the checked folders, in order."""
    found = []
    for folder in FOLDERS:
        for where, _, names in os.walk(os.path.join(root, folder)):
            found += [os.path.join(where, n) for n in names
                      if n.endswith(ENDINGS)]
    return sorted(found)


def uncommented(path):
    """(line number, name) of each definition with no comment before it."""
    with open(path, encoding='utf-8') as source:
        lines = source.read().split('\n')
    missing = []
    count = 0
    for i, line in enumerate(lines):
        found = NAME.match(line)
        if (not found or found.group(1) in NOT_FUNCTIONS
                or line.rstrip().endswith(';')):
            continue
        # A definition has its opening brace alone on a line before any ';'.
        j = i
        while (j < len(lines) and lines[j].strip() != '{'
               and ';' not in lines[j]):
            j += 1
        if j >= len(lines) or lines[j].strip() != '{':
            continue
        # Up over the return type and any template or specifier lines.
        k = i - 1
        while (k >= 0 and lines[k].strip()
               and not lines[k].lstrip().startswith(('//', '/*', '*', '#'))
               and not lines[k].rstrip().endswith((';', '}', '{'))):
            k -= 1
        count += 1
        if not (k >= 0 and (lines[k].lstrip().startswith('//')
                            or lines[k].rstrip().endswith('*/'))):
            missing.append((i + 1, found.group(1)))
    return count, missing


def main():
    """Checks the tree named on the command line; exit status 1 on a miss."""
    if len(sys.argv) != 2:
        print('usage: check_function_comments.py <repository root>')
        return 2
    total = 0
    bad = 0
    for path in source_files(sys.argv[1]):
        count, missing = uncommented(path)
        total += count
        for line, name in missing:
            bad += 1
            print('%s:%d: %s has no comment before it'
                  % (os.path.relpath(path, sys.argv[1]), line, name))
    print('%d function definitions, %d without a comment before them'
          % (total, bad))
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
