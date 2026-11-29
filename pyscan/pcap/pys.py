from pyext import Scanner


def main():
    scanner = Scanner(
        cidr="10.4.81.1",
        ports=[23],
        source_port=3389,
        sequence_key=b"replace-with-your-secret-key",
        packets_per_second=100,
        bucket_width=65535,
        cooldown_ms=20000,
        exclude_private=True,
    )

    try:
        scanner.start()
        scanner.wait()

        print(f"Sent {scanner.total_packets} SYN packets")
        for ip, port in scanner.results(open_only=True):
            print(f"OPEN {ip}:{port}")
    finally:
        scanner.close()


if __name__ == "__main__":
    main()