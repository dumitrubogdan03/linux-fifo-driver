# bytefifo – Linux character device driver

A Linux kernel module that creates `/dev/bytefifo`, a character device backed by a FIFO buffer in the kernel. Bytes written to the device are read back in the same order, and the driver handles the cases a real device driver has to handle: blocking and non-blocking I/O, `poll`/`select`, `ioctl` commands, and several processes using the device at the same time.

![driver](https://github.com/dumitrubogdan03/linux-fifo-driver/actions/workflows/driver.yml/badge.svg)

## What it does

| Call | Behaviour |
|---|---|
| `write()` | copies the bytes into the FIFO. If it is full, it sleeps until a reader frees space, or returns `EAGAIN` with `O_NONBLOCK`. If only part fits, it returns the number of bytes copied |
| `read()` | returns the oldest bytes. If the FIFO is empty, it sleeps until a writer adds data, or returns `EAGAIN` with `O_NONBLOCK` |
| `poll()` | `POLLIN` when there is data to read, `POLLOUT` when there is free space |
| `ioctl(BYTEFIFO_CLEAR)` | empties the FIFO and wakes up the sleeping writers |
| `ioctl(BYTEFIFO_GET_USED)` | bytes waiting to be read |
| `ioctl(BYTEFIFO_GET_SIZE)` | capacity of the FIFO |

The capacity is a module parameter: `sudo insmod bytefifo.ko buffer_size=8192` (a power of two).

## How it works

- **Registration:** `alloc_chrdev_region` gets a major/minor number, `cdev_add` connects it to the file operations, and `class_create` + `device_create` let udev create `/dev/bytefifo` with mode `0666`.
- **Buffer:** the kernel's `kfifo`, with `kfifo_to_user` / `kfifo_from_user` copying directly between the FIFO and user memory.
- **Locking:** a mutex protects the FIFO. It is released before sleeping, otherwise a sleeping reader would keep the lock and no writer could add data.
- **Sleeping:** two wait queues, one for readers waiting for data and one for writers waiting for space. A read wakes the writers, and a write wakes the readers.
- **Cleanup:** if a step of `module_init` fails, the previous steps are undone in reverse order.

## Build and run

```bash
sudo apt install linux-headers-$(uname -r)    # on a Raspberry Pi: raspberrypi-kernel-headers
make
sudo insmod bytefifo.ko
echo hello > /dev/bytefifo
cat /dev/bytefifo                              # prints hello, then waits for more data (Ctrl+C)
sudo rmmod bytefifo
```

## Tests

`tests/test_bytefifo.py` checks the driver from user space with pytest: order of the bytes, partial reads, short writes when the FIFO is full, `EAGAIN` in non-blocking mode, `poll` events, a blocking read that wakes up when another thread writes, and the `ioctl` commands.

```bash
pip install pytest
pytest tests -v
```

On every push, GitHub Actions builds the module against the kernel of the runner, loads it, runs the tests and unloads it.
