// SPDX-License-Identifier: GPL-2.0
#include <linux/cdev.h>
#include <linux/device.h>
#include <linux/fs.h>
#include <linux/kfifo.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/poll.h>
#include <linux/uaccess.h>
#include <linux/version.h>
#include <linux/wait.h>

#include "bytefifo.h"

#define DEVICE_NAME "bytefifo"

// the size of the buffer can be changed when the module is loaded (insmod bytefifo.ko buffer_size=8192)
static unsigned int buffer_size = 4096;
module_param(buffer_size, uint, 0444);
MODULE_PARM_DESC(buffer_size, "FIFO capacity in bytes, should be a power of two (default 4096)");

static dev_t devt;  // the number of the device (major and minor)
static struct cdev fifo_cdev;
static struct class *fifo_class;

static struct kfifo fifo;  // the buffer where the bytes are kept untill someone reads them
static DEFINE_MUTEX(fifo_lock);  // only one program can change the buffer at a time
static DECLARE_WAIT_QUEUE_HEAD(read_queue);  // here sleep the programs that want to read when the buffer is empty
static DECLARE_WAIT_QUEUE_HEAD(write_queue);  // here sleep the programs that want to write when the buffer is full

// called when a program reads from /dev/bytefifo
static ssize_t fifo_read(struct file *file, char __user *buf, size_t count, loff_t *ppos)
{
	unsigned int copied;
	int ret;

	if (mutex_lock_interruptible(&fifo_lock))
		return -ERESTARTSYS;

	while (kfifo_is_empty(&fifo)) {
		// the lock is released before sleeping, otherwise a writer could never add data and the reader would sleep forever
		mutex_unlock(&fifo_lock);
		if (file->f_flags & O_NONBLOCK)  // if the file was opened as non blocking it returns right away
			return -EAGAIN;
		if (wait_event_interruptible(read_queue, !kfifo_is_empty(&fifo)))
			return -ERESTARTSYS;
		if (mutex_lock_interruptible(&fifo_lock))
			return -ERESTARTSYS;
	}

	ret = kfifo_to_user(&fifo, buf, count, &copied);  // copies the oldest bytes directly to the program
	mutex_unlock(&fifo_lock);
	if (ret)
		return ret;

	// now there is free space, so a writer that sleeps can continue
	wake_up_interruptible(&write_queue);
	return copied;
}

// called when a program writes to /dev/bytefifo, it works the same as the read but in the other direction
static ssize_t fifo_write(struct file *file, const char __user *buf, size_t count, loff_t *ppos)
{
	unsigned int copied;
	int ret;

	if (count == 0)
		return 0;

	if (mutex_lock_interruptible(&fifo_lock))
		return -ERESTARTSYS;

	while (kfifo_is_full(&fifo)) {
		mutex_unlock(&fifo_lock);
		if (file->f_flags & O_NONBLOCK)
			return -EAGAIN;
		if (wait_event_interruptible(write_queue, !kfifo_is_full(&fifo)))
			return -ERESTARTSYS;
		if (mutex_lock_interruptible(&fifo_lock))
			return -ERESTARTSYS;
	}

	// it copies only what fits, the program sees how many bytes were written and sends the rest later
	ret = kfifo_from_user(&fifo, buf, count, &copied);
	mutex_unlock(&fifo_lock);
	if (ret)
		return ret;

	wake_up_interruptible(&read_queue);  // there is new data, so the readers are woke up
	return copied;
}

// tells select/poll if the device can be read (there is data) or written (there is free space)
static __poll_t fifo_poll(struct file *file, poll_table *wait)
{
	__poll_t mask = 0;

	poll_wait(file, &read_queue, wait);
	poll_wait(file, &write_queue, wait);

	mutex_lock(&fifo_lock);
	if (!kfifo_is_empty(&fifo))
		mask |= EPOLLIN | EPOLLRDNORM;
	if (!kfifo_is_full(&fifo))
		mask |= EPOLLOUT | EPOLLWRNORM;
	mutex_unlock(&fifo_lock);

	return mask;
}

// extra comands that are not read or write
static long fifo_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	unsigned int value;

	switch (cmd) {
	case BYTEFIFO_CLEAR:
		mutex_lock(&fifo_lock);
		kfifo_reset(&fifo);
		mutex_unlock(&fifo_lock);
		wake_up_interruptible(&write_queue);
		return 0;

	case BYTEFIFO_GET_USED:
		mutex_lock(&fifo_lock);
		value = kfifo_len(&fifo);
		mutex_unlock(&fifo_lock);
		return put_user(value, (unsigned int __user *)arg);

	case BYTEFIFO_GET_SIZE:
		value = kfifo_size(&fifo);
		return put_user(value, (unsigned int __user *)arg);

	default:
		return -ENOTTY;
	}
}

// the functions called by the kernel for every operation on the file
static const struct file_operations fifo_fops = {
	.owner = THIS_MODULE,
	.read = fifo_read,
	.write = fifo_write,
	.poll = fifo_poll,
	.unlocked_ioctl = fifo_ioctl,
	.llseek = noop_llseek,
};

// /dev/bytefifo can be used by every user, so the tests dont need sudo
#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 2, 0)
static char *fifo_devnode(const struct device *dev, umode_t *mode)
#else
static char *fifo_devnode(struct device *dev, umode_t *mode)
#endif
{
	if (mode)
		*mode = 0666;
	return NULL;
}

// runs when the module is loaded (insmod)
static int __init fifo_init(void)
{
	struct device *dev;
	int ret;

	ret = kfifo_alloc(&fifo, buffer_size, GFP_KERNEL);
	if (ret)
		return ret;

	ret = alloc_chrdev_region(&devt, 0, 1, DEVICE_NAME);  // gets a free device number
	if (ret)
		goto err_fifo;

	// connects the device number with the functions above
	cdev_init(&fifo_cdev, &fifo_fops);
	ret = cdev_add(&fifo_cdev, devt, 1);
	if (ret)
		goto err_region;

// class_create changed in kernel 6.4, so both versions are supported
#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 4, 0)
	fifo_class = class_create(DEVICE_NAME);
#else
	fifo_class = class_create(THIS_MODULE, DEVICE_NAME);
#endif
	if (IS_ERR(fifo_class)) {
		ret = PTR_ERR(fifo_class);
		goto err_cdev;
	}
	fifo_class->devnode = fifo_devnode;

	dev = device_create(fifo_class, NULL, devt, NULL, DEVICE_NAME);  // after this the system creates /dev/bytefifo
	if (IS_ERR(dev)) {
		ret = PTR_ERR(dev);
		goto err_class;
	}

	pr_info("bytefifo: /dev/%s ready, %u bytes\n", DEVICE_NAME, kfifo_size(&fifo));
	return 0;

// if a step fails, everything done before it is undone in the reverse order
err_class:
	class_destroy(fifo_class);
err_cdev:
	cdev_del(&fifo_cdev);
err_region:
	unregister_chrdev_region(devt, 1);
err_fifo:
	kfifo_free(&fifo);
	return ret;
}

// runs when the module is removed (rmmod)
static void __exit fifo_exit(void)
{
	device_destroy(fifo_class, devt);
	class_destroy(fifo_class);
	cdev_del(&fifo_cdev);
	unregister_chrdev_region(devt, 1);
	kfifo_free(&fifo);
	pr_info("bytefifo: unloaded\n");
}

module_init(fifo_init);
module_exit(fifo_exit);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("Bogdan-Marian Dumitru");
MODULE_DESCRIPTION("Character device with a blocking FIFO buffer, poll and ioctl support");
