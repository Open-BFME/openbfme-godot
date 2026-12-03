# ISMOBILE-1 (every RotWK caller of Object::isMobile RW 0x690E97 uses the whole body) and ATTACKMOVE-2 (AIAttackMoveToState's retry tail RW 0x755798): tests.
# Included from engine/CMakeLists.txt so the lane's file lists stay out of the shared list. The code changes live in existing simulation sources.

set(OPENBFME_ISMOBILE1_TESTS
    tests/test_ismobile1.cpp
    tests/test_attackmove2.cpp)
