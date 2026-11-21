# Job records shared with the companion

Copies of the companion's `companion/src/test/resources/job-records`. Both apps keep the same record of a job; these
files are what "the same" is checked against, and `tests/slic3rutils/test_u1_job_journal.cpp` reads every one of them.

- `desktop-written/`: records the desktop wrote. Each must be read, and written back with nothing in it changed.
- `derived/`: states a record only passes through, made by hand from a written one. Read and written back the same way.
- `untrustworthy/`: records neither app may trust. Each must be listed as unreadable and never repaired.

A file changed on one side is copied to the other in the same change.
