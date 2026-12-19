If this pull request changes no file matching `engine/tests/data/**/*.hashes`, stop now and make your entire final response exactly `All clear`.

Review only the hash pins that this pull request changes. Rule 3 in `REVIEW.md` at the repository root says what a pin change needs.

For each changed pin file, find the code change in the pull request that explains the new hashes, and find the `// pin: <reason>` comment that the pull request adds to a C++ test under `engine/tests/`.

If the comment is missing, or the reason does not fit the code change, report at most one finding, on a changed pin file, saying what is missing or what does not fit. Do not report anything else in the pull request.

When nothing is wrong, make your entire final response exactly `All clear`.
