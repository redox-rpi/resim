
#include "MmioHost.hpp"
#include "Log.hpp"

#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <netdb.h>
#include <netinet/tcp.h>
#include <cstring>
#include <stdexcept>
#include <sstream>
#include <unistd.h>
#include <cassert>
#include <cstdlib>

const uintptr_t GPFSEL1 = 0x200004;
const uintptr_t GPSET0 = 0x20001C;
const uintptr_t GPCLR0 = 0x200028;
const uintptr_t GPPUD = 0x200094;
const uintptr_t GPPUDCLK0 = 0x200098;

const uintptr_t AUX_ENABLES = 0x215004;
const uintptr_t AUX_MU_IO_REG = 0x215040;
const uintptr_t AUX_MU_IER_REG = 0x215044;
const uintptr_t AUX_MU_IIR_REG = 0x215048;
const uintptr_t AUX_MU_LCR_REG = 0x21504C;
const uintptr_t AUX_MU_MCR_REG = 0x215050;
const uintptr_t AUX_MU_LSR_REG = 0x215054;
const uintptr_t AUX_MU_MSR_REG = 0x215058;
const uintptr_t AUX_MU_SCRATCH = 0x21505C;
const uintptr_t AUX_MU_CNTL_REG = 0x215060;
const uintptr_t AUX_MU_STAT_REG = 0x215064;
const uintptr_t AUX_MU_BAUD_REG = 0x215068;

/* PL011 UART0: output only (rpi-open-firmware prints here) */
const uintptr_t UART0_DR = 0x201000;
const uintptr_t UART0_FR = 0x201018;

const uintptr_t ST_CLO = 0x003004;
const uintptr_t ST_CHI = 0x003008;

const uintptr_t MMIO_BASE = 0x7e000000;

MmioHost::MmioHost(Log *log) {
	for (int i = 0; i < 5; i++)
	      gpio.gpfsel[i] = 0;
	gpio.gppud = 0;
	gpio.gppudclk0 = 0;

	aux.enables = 0;
	aux.mini_uart.baud_reg = 0;
	
	this->log = log;
	const char *m = getenv("VC4EMUL_MMIO");
	toggle = m && !strcmp(m, "toggle");
	const char *in = getenv("VC4EMUL_STDIN");
	stdin_in = in && *in && *in != '0';
	/* VC4EMUL_MMIO_FIXED=file: lines "address value" (hex, bus
	   addresses 0x7exxxxxx); reads of such a register without a model
	   give that value, e.g. a status register's "done" */
	const char *fx = getenv("VC4EMUL_MMIO_FIXED");
	if (fx) {
		FILE *in = fopen(fx, "r");
		if (!in)
			throw std::runtime_error("VC4EMUL_MMIO_FIXED: cannot read the file");
		char line[256];
		while (fgets(line, sizeof line, in)) {
			unsigned long a, v;
			if (line[0] == '#' || sscanf(line, "%lx %lx", &a, &v) != 2)
				continue;
			fixed[a - MMIO_BASE] = (uint32_t)v;
		}
		fclose(in);
	}
}

MmioHost::~MmioHost() {
}

void MmioHost::executeWrite(uintptr_t address,
                             uint64_t value,
                             unsigned int size) {
	if (size != 4) {
		throw std::runtime_error("Unimplemented memory write operand size.");
	}
	uintptr_t offset = address - MMIO_BASE;
	switch (offset) {
		case GPFSEL1:
			gpio.gpfsel[1] = value;
			break;
		case GPPUD:
			gpio.gppud = value;
			break;
		case GPPUDCLK0:
			gpio.gppudclk0 = value;
			break;
		case AUX_ENABLES:
			aux.enables = value;
			break;
		case AUX_MU_IER_REG:
		case AUX_MU_IIR_REG:
		case AUX_MU_LCR_REG:
		case AUX_MU_MCR_REG:
		case AUX_MU_LSR_REG:
		case AUX_MU_MSR_REG:
		case AUX_MU_SCRATCH:
		case AUX_MU_CNTL_REG:
		case AUX_MU_STAT_REG:
		case AUX_MU_BAUD_REG:
			break;

		case UART0_DR:
			if ((value & 0xff) != '\r')
				putchar(value & 0xff);
			break;

		case AUX_MU_IO_REG:
			/* Alt function 5 for GPIO #14.  */
			if (((gpio.gpfsel[1] >> 12) & 7) == 2
			    && (aux.enables & 1) != 0)
				putchar (value);
			break;
		
		default:
			log->debug ("mmio", "Unknown MMIO address %08x",
				    (int) offset);
	}
}

uint64_t MmioHost::executeRead(uintptr_t address,
                                unsigned int size) {
	if (size != 4) {
		throw std::runtime_error("Unimplemented memory read operand size.");
	}
	uintptr_t offset = address - MMIO_BASE;
	uint64_t value = 0;

	switch (offset) {
		case GPFSEL1:
			value = gpio.gpfsel[1];
			break;
		case GPPUD:
			value = gpio.gppud;
			break;
		case GPPUDCLK0:
			value = gpio.gppudclk0;
			break;
		case AUX_ENABLES:
			value = aux.enables;
			break;
		case AUX_MU_IER_REG:
		case AUX_MU_IIR_REG:
		case AUX_MU_LCR_REG:
		case AUX_MU_MCR_REG:
		case AUX_MU_MSR_REG:
		case AUX_MU_SCRATCH:
		case AUX_MU_CNTL_REG:
		case AUX_MU_STAT_REG:
		case AUX_MU_BAUD_REG:
			break;
		case AUX_MU_LSR_REG:
			/* Transmitter is always empty.  */
			value = 0x20;
			break;
		case AUX_MU_IO_REG:
			break;
		case UART0_FR:
			/* TX FIFO empty; RX FIFO empty unless VC4EMUL_STDIN=1
			   and stdin has a byte left (read on demand, so input
			   comes through a pipe as the firmware asks for it) */
			value = 0x80;
			if (stdin_in && rx < 0 && (fflush(stdout),
			    (rx = getchar()) < 0)) {
				/* the firmware waits for input after the end of
				   stdin: every command has run, stop here */
				fprintf(stderr, "VC4EMUL_STDIN: end of input\n");
				exit(0);
			}
			if (rx < 0)
				value |= 0x10;
			break;
		case UART0_DR:
			if (rx >= 0)
				value = (uint32_t)rx, rx = -1;
			break;
		/* the 1 MHz system timer: one microsecond per read, so that
		   firmware delay loops end (no relation to simulated time) */
		case ST_CLO:
			value = (uint32_t)++timer_us;
			break;
		case ST_CHI:
			value = (uint32_t)(timer_us >> 32);
			break;
		default:
			/* VC4EMUL_MMIO=toggle: a register without a model reads
			   0, then all ones, then 0, ... (per address), so that a
			   wait for a status bit, set or clear, ends; firmware
			   boots run through to their output (a boot check that
			   compares two builds, not a model of the chip) */
			if (fixed.count(offset)) {
				value = fixed[offset];
			} else if (toggle) {
				uint32_t &t = toggled[offset];
				value = t;
				t = ~t;
			}
			log->debug ("mmio", "Unknown MMIO address %08x",
				    (int) offset);
	}
	return value;
}
