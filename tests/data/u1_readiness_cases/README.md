# Readiness cases shared with the companion

Copies of the companion's `companion/src/test/resources/readiness-cases`. They say what a prepared G-code file says
about itself (`gcode-facts.json`) and when a Snapmaker U1 may be sent a start for it (`u1-start.json`). Both apps
must give the same answers; `tests/slic3rutils/test_u1_job_journal.cpp` runs `read_gcode_facts()` and
`start_blocker()` on every case.

A file changed on one side is copied to the other in the same change.
