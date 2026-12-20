# Acquiring a transmission

From the host sweeps (see `PERFORMANCE_RESULTS.md`):

- Preamble is not needed for 1200 and 2400 baud; with none at all, 512 baud recovered 8 of 10.
- Starting to listen mid-transmission loses the pages whose address word had already passed. Later pages decode.
- Carrier offset up to +/-5 kHz is absorbed. At +/-7.5 kHz results degrade; there is no frequency search.
- The SIGNAL tab's OFFSET shows the measured tuning error once locked.

Scanning visits one channel at a time, so a page on another channel during that dwell is missed. For a single known
frequency use SINGLE. The scanner itself was not re-audited in this pass.
