"""The structure limits: one table for every graded module (owner decision of #31, 2026-11-29). Gate-owned; a product
never configures them, and nothing about a module (no declared level) changes them.

A function body is measured from the line of `{` to the line of `}`, both included. `statements` and `line_length`
close two ways of hiding size (a body packed into few lines, a file packed into few long lines); `line_length` is the
longest physical line of a file, in bytes. Test code gets its own table (#262).
"""

from collections import namedtuple

Limits = namedtuple("Limits", "function_lines file_lines params nesting cyclomatic statements line_length")

LIMITS = Limits(function_lines=20, file_lines=500, params=4, nesting=3, cyclomatic=10, statements=20, line_length=160)
