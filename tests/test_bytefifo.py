import errno
import fcntl
import os
import select
import struct
import threading
import time

import pytest

DEVICE = "/dev/bytefifo"

pytestmark = pytest.mark.skipif(not os.path.exists(DEVICE), reason="bytefifo module is not loaded")  # the tests are skiped if the driver is not loaded


# the ioctl numbers are made the same way as the _IO and _IOR macros from the kernel
def ioc(direction, type_char, number, size):
    return (direction << 30) | (size << 16) | (ord(type_char) << 8) | number


IOC_NONE, IOC_READ = 0, 2
BYTEFIFO_CLEAR = ioc(IOC_NONE, "b", 0, 0)
BYTEFIFO_GET_USED = ioc(IOC_READ, "b", 1, 4)
BYTEFIFO_GET_SIZE = ioc(IOC_READ, "b", 2, 4)


def ioctl_uint(fd, command):
    buf = bytearray(4)
    fcntl.ioctl(fd, command, buf)
    return struct.unpack("I", buf)[0]


# every test starts with an empty buffer
@pytest.fixture
def fd():
    fd = os.open(DEVICE, os.O_RDWR | os.O_NONBLOCK)
    fcntl.ioctl(fd, BYTEFIFO_CLEAR)
    yield fd
    os.close(fd)


def test_read_returns_written_bytes(fd):
    os.write(fd, b"hello")
    assert os.read(fd, 100) == b"hello"


def test_bytes_keep_their_order_across_reads(fd):
    os.write(fd, b"0123456789")
    assert os.read(fd, 4) == b"0123"
    assert os.read(fd, 6) == b"456789"


def test_get_used_counts_waiting_bytes(fd):
    os.write(fd, b"abc")
    assert ioctl_uint(fd, BYTEFIFO_GET_USED) == 3
    os.read(fd, 1)
    assert ioctl_uint(fd, BYTEFIFO_GET_USED) == 2


def test_clear_empties_the_fifo(fd):
    os.write(fd, b"data")
    fcntl.ioctl(fd, BYTEFIFO_CLEAR)
    assert ioctl_uint(fd, BYTEFIFO_GET_USED) == 0


# in non blocking mode, reading from an empty buffer returns an error instead of waiting
def test_empty_fifo_nonblocking_read_raises_eagain(fd):
    with pytest.raises(BlockingIOError):
        os.read(fd, 10)


# the buffer takes only how much fits, the rest is refused
def test_full_fifo_accepts_only_what_fits(fd):
    size = ioctl_uint(fd, BYTEFIFO_GET_SIZE)
    assert os.write(fd, b"x" * (size + 100)) == size
    with pytest.raises(BlockingIOError):
        os.write(fd, b"y")


def test_poll_reports_readable_only_when_there_is_data(fd):
    poller = select.poll()
    poller.register(fd, select.POLLIN | select.POLLOUT)

    events = dict(poller.poll(0))[fd]
    assert not events & select.POLLIN
    assert events & select.POLLOUT

    os.write(fd, b"z")
    assert dict(poller.poll(0))[fd] & select.POLLIN


# the read waits in the driver untill the timer writes after 0.2 seconds
def test_blocking_read_waits_for_a_writer(fd):
    reader = os.open(DEVICE, os.O_RDONLY)
    threading.Timer(0.2, os.write, args=(fd, b"late")).start()

    start = time.monotonic()
    data = os.read(reader, 10)
    elapsed = time.monotonic() - start
    os.close(reader)

    assert data == b"late"
    assert elapsed >= 0.15


# an unknown comand must give the ENOTTY error
def test_unknown_ioctl_is_rejected(fd):
    with pytest.raises(OSError) as error:
        fcntl.ioctl(fd, ioc(IOC_NONE, "b", 99, 0))
    assert error.value.errno == errno.ENOTTY
