#ifndef BYTEFIFO_H
#define BYTEFIFO_H

#include <linux/ioctl.h>

#define BYTEFIFO_MAGIC 'b'  // a letter that makes the ioctl comands of this driver different from the other drivers

#define BYTEFIFO_CLEAR    _IO(BYTEFIFO_MAGIC, 0)  // empties the buffer
#define BYTEFIFO_GET_USED _IOR(BYTEFIFO_MAGIC, 1, unsigned int)  // how many bytes are waiting to be read
#define BYTEFIFO_GET_SIZE _IOR(BYTEFIFO_MAGIC, 2, unsigned int)  // the total size of the buffer

#endif
