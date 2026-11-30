#ifndef NET_SELFTEST_H
#define NET_SELFTEST_H

/* Deterministic, window-less validation of the network wire codec and the
 * loopback socket transport. Returns true when every check passes. */
bool Net_SelfTest(void);

#endif
