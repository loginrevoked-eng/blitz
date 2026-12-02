1. 
	• he Fix: Switch to pcap_sendqueue_alloc() + pcap_sendqueue_queue() + pcap_sendqueue_transmit(..., 0). Batching 256–1,024 packets into a single kernel transition with sync = 0 (send as fast as possible, ignoring packet timestamps) typically jumps Windows/Npcap throughput from 5 kpps straight to 100k–500k+ kpps.
2. Per-Packet SHA-256 Cookie Calculation (nanosha256.h):
	• Computing a full 64-round SHA-256 block for every single SYN packet in software adds significant CPU cycles before the packet even touches Npcap.
	• The Fix: Swap SHA-256 for SipHash-2-4 (what Linux's kernel uses for TCP SYN cookies) or HalfSipHash / Murmur3 / XXH3 with a random per-scan 128-bit secret key. It's 10–20× faster than SHA-256 and cryptographically strong enough against off-path spoofing for the lifetime of a scan.
3. Sleep Granularity in throtller/rate.c:
	• If your rate limiter calls Sleep(1) on Windows when tokens run dry, Windows' default timer resolution is 15.6 ms (even with timeBeginPeriod(1), it's 1 ms). Sleeping 1 ms after every small burst hard-caps your loop.
	• The Fix: Use a token bucket + QueryPerformanceCounter (QPC) busy-spin for sub-millisecond waits, and only yield/sleep if the wait exceeds >2 ms.
4. NIC Hardware Offloads & Miniport Queues:
	• Consumer Wi-Fi adapters and USB Ethernet dongles frequently choke at 5–10 kpps on raw packet injection. Wired PCIe Ethernet (Intel/Realtek) with Interrupt Moderation tuned and Large Send Offload / Checksum Offload disabled (since you compute IP/TCP checksums manually) performs vastly better.