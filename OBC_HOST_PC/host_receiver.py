
import socket
import csv
import time
import tempfile

from pathlib import Path
from datetime import datetime
from contextlib import ExitStack


# ====================================
# 1. HOST CONFIGURATION
# ====================================

HOST_IP = "0.0.0.0"
HOST_PORT = 5001

NUM_SLAVES = 4
CHANNELS_PER_SLAVE = 4

HEADER_SIZE = 3
MAX_PAYLOAD = 65535

ACK_OK = 0x00


# ====================================
# 2. RECEIVE EXACT NUMBER OF BYTES
# ====================================

def receive_exact(connection, size, allow_eof=False):

    data = bytearray()

    while len(data) < size:

        block = connection.recv(size - len(data))

        if not block:

            if allow_eof and not data:
                return None

            raise ConnectionError(
                "Connection closed during frame reception"
            )

        data.extend(block)

    return bytes(data)


# ====================================
# 3. RECEIVE COMPACT HOST FRAME
# ====================================

def receive_frame(connection):

    header = receive_exact(
        connection,
        HEADER_SIZE,
        allow_eof=True
    )

    if header is None:
        return None

    # Original FPGA response header
    packed_header = header[0]

    # Decode four 2-bit fields
    slave = (packed_header >> 6) & 0x03
    channel = (packed_header >> 4) & 0x03
    ack = (packed_header >> 2) & 0x03
    flags = packed_header & 0x03

    # Decode payload length: MSB followed by LSB
    length = (header[1] << 8) | header[2]

    # Validate received header
    if not 0 <= slave < NUM_SLAVES:
        raise ValueError("Invalid slave address")

    if not 0 <= channel < CHANNELS_PER_SLAVE:
        raise ValueError("Invalid channel address")

    if ack != ACK_OK:
        raise ValueError(
            f"Invalid ACK: {ack}"
        )

    if not 1 <= length <= MAX_PAYLOAD:
        raise ValueError(
            f"Invalid payload length: {length}"
        )

    # Receive complete original OBC payload
    payload = receive_exact(connection, length)

    return slave, channel, ack, flags, packed_header, payload


# ====================================
# 4. DISPLAY SESSION SUMMARY
# ====================================

def print_summary(counts, records, elapsed):

    total = sum(counts.values())
    largest = max(counts.values(), default=0)

    application_overhead = records * HEADER_SIZE
    application_bytes = total + application_overhead

    print("\n================================")
    print("FINAL HOST CAPTURE REPORT")
    print("================================")

    print(f"Received records: {records:,}")
    print(f"Received payload: {total:,} B")
    print(f"Application headers: {application_overhead:,} B")
    print(f"TCP application data: {application_bytes:,} B")
    print(f"Session duration: {elapsed:.3f} s")

    if elapsed > 0:

        print(
            f"Average payload rate: "
            f"{total / elapsed / 1000:.3f} KB/s"
        )

        print(
            f"Average application data rate: "
            f"{application_bytes / elapsed / 1000:.3f} KB/s"
        )

    if application_bytes > 0:

        print(
            f"Application payload efficiency: "
            f"{100 * total / application_bytes:.3f}%"
        )

    print("\nCHANNEL-WISE DATA COLLECTION")

    for (slave, channel), count in counts.items():

        width = int(
            30 * count / largest
        ) if largest else 0

        bar = "#" * width

        print(
            f"S{slave + 1} CH{channel + 1} | "
            f"{count:12,} B | {bar}"
        )


# ====================================
# 5. CAPTURE AND STORE OBC DATA
# ====================================

def capture(connection, folder):

    counts = {}
    records = 0

    start = time.monotonic()
    last_report = start

    status = "TCP CONNECTION CLOSED AT RECORD BOUNDARY"

    with ExitStack() as stack:

        channel_files = {}

        # Create one file per OBC channel
        for slave in range(NUM_SLAVES):

            for channel in range(CHANNELS_PER_SLAVE):

                key = (slave, channel)

                filename = (
                    f"S{slave + 1}_CH{channel + 1}.bin"
                )

                channel_files[key] = stack.enter_context(
                    open(folder / filename, "wb")
                )

                counts[key] = 0

        # Create transfer statistics file
        csv_file = stack.enter_context(
            open(
                folder / "transfer_log.csv",
                "w",
                newline=""
            )
        )

        writer = csv.writer(csv_file)

        writer.writerow([
            "Time_s",
            "Record_number",
            "Slave",
            "Channel",
            "Packed_header",
            "ACK",
            "Flags",
            "Payload_bytes",
            "Channel_file_offset",
            "Cumulative_channel_bytes"
        ])

        try:

            while True:

                frame = receive_frame(connection)

                if frame is None:
                    break

                (
                    slave,
                    channel,
                    ack,
                    flags,
                    packed_header,
                    payload
                ) = frame

                key = (slave, channel)

                offset = counts[key]

                # Store raw OBC payload without modification
                written = channel_files[key].write(
                    payload
                )

                if written != len(payload):

                    raise OSError(
                        "Incomplete file write"
                    )

                counts[key] += len(payload)

                records += 1

                elapsed = time.monotonic() - start

                # Log received record metadata
                writer.writerow([
                    f"{elapsed:.6f}",
                    records,
                    slave + 1,
                    channel + 1,
                    f"0x{packed_header:02X}",
                    ack,
                    flags,
                    len(payload),
                    offset,
                    counts[key]
                ])

                # Display live statistics once per second
                now = time.monotonic()

                if now - last_report >= 1:

                    total = sum(counts.values())

                    print(
                        f"Records: {records:,} | "
                        f"Data: {total:,} B | "
                        f"Average rate: "
                        f"{total / elapsed / 1000:.2f} KB/s"
                    )

                    last_report = now

        except KeyboardInterrupt:

            status = "CAPTURE STOPPED BY USER"

        except (ConnectionError, ValueError, OSError) as error:

            status = f"CAPTURE ERROR: {error}"

    # Files are flushed and closed here
    elapsed = time.monotonic() - start

    print(f"\n{status}")

    print_summary(
        counts,
        records,
        elapsed
    )

    print(f"\nSaved capture files: {folder}")


# ====================================
# 6. MAIN TCP SERVER
# ====================================

def main():

    root = Path("captures")

    root.mkdir(exist_ok=True)

    print("================================")
    print("OBC HOST PC RECEIVER")
    print("COMPACT PROTOCOL - 3 BYTE HEADER")
    print("================================")

    with socket.socket(
        socket.AF_INET,
        socket.SOCK_STREAM
    ) as server:

        server.setsockopt(
            socket.SOL_SOCKET,
            socket.SO_REUSEADDR,
            1
        )

        server.bind((HOST_IP, HOST_PORT))

        server.listen(1)

        print(f"Listening on TCP port {HOST_PORT}")

        print("Waiting for Arduino master...")

        connection, address = server.accept()

        with connection:

            print(f"Master connected: {address}")

            timestamp = datetime.now().strftime(
                "%Y%m%d_%H%M%S_"
            )

            folder = Path(tempfile.mkdtemp(
                prefix=timestamp,
                dir=root
            ))

            capture(connection, folder)


if __name__ == "__main__":

    try:

        main()

    except KeyboardInterrupt:

        print("\nReceiver stopped.")

    except OSError as error:

        print(f"Receiver error: {error}")
