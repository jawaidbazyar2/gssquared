file(READ wrapper code HEX)
string(REGEX REPLACE "(..)" "0x\\1," bytes "${code}")
file(WRITE wrapper.inc "${bytes}\n")
