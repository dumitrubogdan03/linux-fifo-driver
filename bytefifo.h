#ifndef BYTEFIFO_H
#define BYTEFIFO_H

#include <linux/ioctl.h>

#define BYTEFIFO_MAGIC 'b'

#define BYTEFIFO_CLEAR    _IO(BYTEFIFO_MAGIC, 0)
#define BYTEFIFO_GET_USED _IOR(BYTEFIFO_MAGIC, 1, unsigned int)
#define BYTEFIFO_GET_SIZE _IOR(BYTEFIFO_MAGIC, 2, unsigned int)

#endif
