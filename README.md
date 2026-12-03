# Linux FIFO Character Device Driver

This project implements a **Linux kernel module** that creates a **character device**, `/dev/bytefifo`. Everything written to the device is stored in a **FIFO buffer** inside the kernel and can be read back in the same order, like a pipe between programs.

I made this project to understand how a driver works inside the Linux kernel. The driver is built and tested automatically on Ubuntu with GitHub Actions, every time I push code.

## Features

- Write bytes to `/dev/bytefifo` and read them back in the same order
- **Blocking I/O**: reading waits for data, writing waits for free space
- **Non-blocking I/O**: with `O_NONBLOCK`, the calls return immediately with `EAGAIN`
- **poll / select** support, to know when the device can be read or written
- **ioctl** commands to clear the buffer and check how full it is
- Safe use from several programs at the same time
- Automated tests that run on every push with GitHub Actions

## How It Works

1. When the module is loaded, it registers a character device and the system creates `/dev/bytefifo`.
2. A program writes data to the device, and the driver copies it into a FIFO buffer (4096 bytes by default).
3. Another program reads from the device and gets the oldest data first.
4. If the buffer is empty, the reader sleeps until new data arrives. If the buffer is full, the writer sleeps until space is freed.
5. A mutex protects the buffer, so two programs cannot change it at the same time.

## Programming Language and Concepts

- **Programming Language:** C (Linux kernel), Python (tests)
- **Kernel concepts:**
  - **Character device:** `alloc_chrdev_region`, `cdev`, `class_create`, `device_create`
  - **Buffer:** the kernel `kfifo`
  - **Synchronization:** mutex
  - **Sleeping and waking up:** wait queues
  - **Communication with user space:** `read`, `write`, `poll`, `ioctl`
- **Testing:** pytest, GitHub Actions

## ioctl Commands

| Command | What it does |
|---|---|
| `BYTEFIFO_CLEAR` | Empties the buffer |
| `BYTEFIFO_GET_USED` | Returns how many bytes are waiting to be read |
| `BYTEFIFO_GET_SIZE` | Returns the size of the buffer |

## How to Run

1. Use a Linux machine (Ubuntu, a virtual machine or a Raspberry Pi).
2. Install the kernel headers and build the module:

```bash
sudo apt install linux-headers-$(uname -r)
make
```

3. Load the module and try it:

```bash
sudo insmod bytefifo.ko
echo hello > /dev/bytefifo
cat /dev/bytefifo
```

4. Run the tests:

```bash
pip install pytest
pytest tests -v
```

5. Remove the module:

```bash
sudo rmmod bytefifo
```

The buffer size can be changed when loading the module: `sudo insmod bytefifo.ko buffer_size=8192`.
