/**
 * Cartridge emulation loops that are framed by cartridge pin S (PHI2).
 *
 * Not a normal header: atari_cart.c includes this file twice.
 *   1st pass, ENGINE(name) = name:      XL/XE timing. The bus macros expand to
 *     exactly the original firmware's loops, so the machine code is unchanged.
 *   2nd pass, ENGINE(name) = name_ras:  stock 400/800 timing, where pin S is
 *     RASTIME rather than PHI2 (see bus_timing.h and the macros in atari_cart.c).
 * CALL_ENGINE() in atari_cart.c picks the version for the detected machine.
 *
 * Write cycle code here only through WAIT_PHI2_HIGH, WAIT_PHI2_LOW and
 * CAPTURE_WRITE, never by polling PHI2_GPIO_MASK directly.
 */

int __not_in_flash_func(ENGINE(emulate_boot_rom))(int atrMode) {
	if (atrMode) RD5_LOW; else RD5_HIGH;
	RD4_LOW;
    cart_d5xx[0x00] = 0x11;	// signal that we are here
    uint32_t pins, last;
    uint16_t addr;
    uint8_t data;
    BUS_CYCLE_VARS
    while (1)
    {
        // wait for phi2 high
		WAIT_PHI2_HIGH(pins);

        if (!(pins & CCTL_GPIO_MASK))
        {   // CCTL low
            if (pins & RW_GPIO_MASK)
            {   // atari is reading
                SET_DATA_MODE_OUT;
                addr = pins & ADDR_GPIO_MASK;
                gpio_put_masked(DATA_GPIO_MASK, ((uint32_t)(cart_d5xx[addr&0xFF])) << 13);
                // wait for phi2 low
                WAIT_PHI2_LOW();
                SET_DATA_MODE_IN;
            }
            else
            {   // atari is writing
                addr = pins & 0xFF;
                // read data bus on falling edge of phi2
                CAPTURE_WRITE(pins, last);
                data = (last & DATA_GPIO_MASK) >> 13;
                cart_d5xx[addr] = data;
                if (addr == 0xDF)	// write to $D5DF
                    break;
            }
        }
        else if (!(pins & S5_GPIO_MASK))
        {   // normal cartridge read
            SET_DATA_MODE_OUT;
            addr = pins & ADDR_GPIO_MASK;
            gpio_put_masked(DATA_GPIO_MASK, ((uint32_t)(boot_rom[addr])) << 13);
            // wait for phi2 low
            WAIT_PHI2_LOW();
            SET_DATA_MODE_IN;
        }
    }
    return data;
}

void __ram_deferred_func(ENGINE(emulate_XEGS_32k))(char switchable) {
	// 32k
	RD4_HIGH;
	RD5_HIGH;

    uint32_t pins, last;
    uint16_t addr;
    uint8_t data;
	unsigned char *bankPtr = &cart_ram[0];
	bool rd4_high = true, rd5_high = true;	// 400/800 MMU

	BUS_CYCLE_VARS
	while (1)
	{
		// wait for phi2 high
		WAIT_PHI2_HIGH(pins);

        if (!(pins & S4_GPIO_MASK) && rd4_high)
		{	// s4 low
            SET_DATA_MODE_OUT;
            addr = pins & ADDR_GPIO_MASK;
            gpio_put_masked(DATA_GPIO_MASK, ((uint32_t)(*(bankPtr+addr))) << 13);
			// wait for phi2 low
			WAIT_PHI2_LOW();
			SET_DATA_MODE_IN;
		}
		else if (!(pins & S5_GPIO_MASK) && rd5_high)
		{	// s5 low
            SET_DATA_MODE_OUT;
            addr = pins & ADDR_GPIO_MASK;
            gpio_put_masked(DATA_GPIO_MASK, ((uint32_t)cart_ram[0x6000|addr]) << 13);
			// wait for phi2 low
			WAIT_PHI2_LOW();
			SET_DATA_MODE_IN;
		}
		else if (!(pins & CCTL_RW_GPIO_MASK))
		{	// CCTL low + write
            // read data bus on falling edge of phi2
            CAPTURE_WRITE(pins, last);
			data = (last & DATA_GPIO_MASK) >> 13;
			// new bank is the low 2 bits written to $D5xx
			bankPtr = &cart_ram[0] + (8192*(data & 3));
			if (switchable) {
				if (data & 0x80) {
					RD4_LOW; RD5_LOW;
					rd4_high = rd5_high = false;
				} else {
					RD4_HIGH; RD5_HIGH;
					rd4_high = rd5_high = true;
				}
			}
		}
	}
}

void __ram_deferred_func(ENGINE(emulate_XEGS_64k))(char switchable) {
	// 64k
	RD4_HIGH;
	RD5_HIGH;

    uint32_t pins, last;
    uint16_t addr;
    uint8_t data;
	unsigned char *bankPtr = &cart_ram[0];
	bool rd4_high = true, rd5_high = true;	// 400/800 MMU

	BUS_CYCLE_VARS
	while (1)
	{
		// wait for phi2 high
		WAIT_PHI2_HIGH(pins);

        if (!(pins & S4_GPIO_MASK) && rd4_high)
		{	// s4 low
            SET_DATA_MODE_OUT;
            addr = pins & ADDR_GPIO_MASK;
            gpio_put_masked(DATA_GPIO_MASK, ((uint32_t)(*(bankPtr+addr))) << 13);
			// wait for phi2 low
			WAIT_PHI2_LOW();
			SET_DATA_MODE_IN;
		}
		else if (!(pins & S5_GPIO_MASK) && rd5_high)
		{	// s5 low
            SET_DATA_MODE_OUT;
            addr = pins & ADDR_GPIO_MASK;
            gpio_put_masked(DATA_GPIO_MASK, ((uint32_t)cart_ram[0xE000|addr]) << 13);
			// wait for phi2 low
			WAIT_PHI2_LOW();
			SET_DATA_MODE_IN;
		}
		else if (!(pins & CCTL_RW_GPIO_MASK))
		{	// CCTL low + write
            // read data bus on falling edge of phi2
            CAPTURE_WRITE(pins, last);
			data = (last & DATA_GPIO_MASK) >> 13;
			// new bank is the low 3 bits written to $D5xx
			bankPtr = &cart_ram[0] + (8192*(data & 7));
			if (switchable) {
				if (data & 0x80) {
					RD4_LOW; RD5_LOW;
					rd4_high = rd5_high = false;
				} else {
					RD4_HIGH; RD5_HIGH;
					rd4_high = rd5_high = true;
				}
			}
		}
	}
}

void __ram_deferred_func(ENGINE(emulate_XEGS_128k))(char switchable) {
	// 128k
	RD4_HIGH;
	RD5_HIGH;

    uint32_t pins, last;
    uint16_t addr;
    uint8_t data;
	unsigned char *bankPtr = &cart_ram[0];
	bool rd4_high = true, rd5_high = true;	// 400/800 MMU

	BUS_CYCLE_VARS
	while (1)
	{
		// wait for phi2 high
		WAIT_PHI2_HIGH(pins);

        if (!(pins & S4_GPIO_MASK) && rd4_high)
		{	// s4 low
            SET_DATA_MODE_OUT;
            addr = pins & ADDR_GPIO_MASK;
            gpio_put_masked(DATA_GPIO_MASK, ((uint32_t)(*(bankPtr+addr))) << 13);
			// wait for phi2 low
			WAIT_PHI2_LOW();
			SET_DATA_MODE_IN;
		}
		else if (!(pins & S5_GPIO_MASK) && rd5_high)
		{	// s5 low
            SET_DATA_MODE_OUT;
            addr = pins & ADDR_GPIO_MASK;
            gpio_put_masked(DATA_GPIO_MASK, ((uint32_t)cart_ram[0x1E000|addr]) << 13);
			// wait for phi2 low
			WAIT_PHI2_LOW();
			SET_DATA_MODE_IN;
		}
		else if (!(pins & CCTL_RW_GPIO_MASK))
		{	// CCTL low + write
            // read data bus on falling edge of phi2
            CAPTURE_WRITE(pins, last);
			data = (last & DATA_GPIO_MASK) >> 13;
			// new bank is the low 4 bits written to $D5xx
			bankPtr = &cart_ram[0] + (8192*(data & 0xF));
			if (switchable) {
				if (data & 0x80) {
					RD4_LOW; RD5_LOW;
					rd4_high = rd5_high = false;
				} else {
					RD4_HIGH; RD5_HIGH;
					rd4_high = rd5_high = true;
				}
			}
		}
	}
}

void __ram_deferred_func(ENGINE(emulate_bounty_bob))() {
	// 40k
	RD4_HIGH;
	RD5_HIGH;

    uint32_t pins;
    uint16_t addr;
	unsigned char *bankPtr1 = &cart_ram[0], *bankPtr2 =  &cart_ram[0x4000];
	BUS_CYCLE_VARS
	while (1)
	{
		// wait for phi2 high
		WAIT_PHI2_HIGH(pins);
		
        if (!(pins & S4_GPIO_MASK))
		{	// s4 low
			SET_DATA_MODE_OUT;
            addr = pins & ADDR_GPIO_MASK;
			if (addr & 0x1000) {
	            gpio_put_masked(DATA_GPIO_MASK, ((uint32_t)(*(bankPtr2+(addr&0xFFF)))) << 13);
				if (addr == 0x1FF6) bankPtr2 = &cart_ram[0x4000];
				else if (addr == 0x1FF7) bankPtr2 = &cart_ram[0x5000];
				else if (addr == 0x1FF8) bankPtr2 = &cart_ram[0x6000];
				else if (addr == 0x1FF9) bankPtr2 = &cart_ram[0x7000];
			}
			else {
				gpio_put_masked(DATA_GPIO_MASK, ((uint32_t)(*(bankPtr1+(addr&0xFFF)))) << 13);
				if (addr == 0x0FF6) bankPtr1 = &cart_ram[0];
				else if (addr == 0x0FF7) bankPtr1 = &cart_ram[0x1000];
				else if (addr == 0x0FF8) bankPtr1 = &cart_ram[0x2000];
				else if (addr == 0x0FF9) bankPtr1 = &cart_ram[0x3000];
			}
		}
		else if (!(pins & S5_GPIO_MASK))
		{	// s5 low
			SET_DATA_MODE_OUT;
			addr = pins & ADDR_GPIO_MASK;
			gpio_put_masked(DATA_GPIO_MASK, ((uint32_t)cart_ram[0x8000|addr]) << 13);
		}
		// wait for phi2 low
		WAIT_PHI2_LOW();
		SET_DATA_MODE_IN;
	}
}

void __ram_deferred_func(ENGINE(emulate_atarimax_128k))() {
	// 128k
	RD4_LOW;
	RD5_HIGH;

    uint32_t bank = 0;
    unsigned char *ramPtr;
    uint32_t pins;
    uint16_t addr;
	bool rd5_high = true;	// 400/800 MMU

	BUS_CYCLE_VARS
	while (1)
	{
        // select the right SRAM base, based on the cartridge bank
		ramPtr = &cart_ram[0] + (8192 * (bank & 0xF));

        // wait for phi2 high
		WAIT_PHI2_HIGH(pins);

        if (!(pins & S5_GPIO_MASK) && rd5_high)
        {   // s5 low
            SET_DATA_MODE_OUT;
            addr = pins & ADDR_GPIO_MASK;
            gpio_put_masked(DATA_GPIO_MASK, ((uint32_t)(*(ramPtr + addr))) << 13);
        }
        else if (!(pins & CCTL_GPIO_MASK))
        {   // CCTL low
            addr = pins & ADDR_GPIO_MASK;
            if ((addr & 0xE0) == 0) {
				bank = addr & 0xF;
				if (addr & 0x10)
					{ RD5_LOW; rd5_high = false; }
				else
					{ RD5_HIGH; rd5_high = true; }
            }
        }
        // wait for phi2 low
        WAIT_PHI2_LOW();
        SET_DATA_MODE_IN;
	}
}

void __ram_deferred_func(ENGINE(emulate_williams))() {
	// williams 32k, 64k
	RD4_LOW;
	RD5_HIGH;

    uint32_t bank = 0;
    unsigned char *bankPtr;
    uint32_t pins;
    uint16_t addr;
	bool rd5_high = true;	// 400/800 MMU

	BUS_CYCLE_VARS
	while (1)
	{
        // select the right SRAM base, based on the cartridge bank
		bankPtr = &cart_ram[0] + (8192*bank);
		// wait for phi2 high
		WAIT_PHI2_HIGH(pins);

        if (!(pins & S5_GPIO_MASK) && rd5_high)
        {   // s5 low
            SET_DATA_MODE_OUT;
            addr = pins & ADDR_GPIO_MASK;
            gpio_put_masked(DATA_GPIO_MASK, ((uint32_t)(*(bankPtr + addr))) << 13);
        }
        else if (!(pins & CCTL_GPIO_MASK))
        {   // CCTL low
            addr = pins & ADDR_GPIO_MASK;
            if ((addr & 0xF0) == 0) {
				bank = addr & 0x07;
				if (addr & 0x08)
					{ RD5_LOW; rd5_high = false; }
				else
					{ RD5_HIGH; rd5_high = true; }
            }
        }
        // wait for phi2 low
        WAIT_PHI2_LOW();
        SET_DATA_MODE_IN;
	}
}

void __ram_deferred_func(ENGINE(emulate_OSS_B))() {
	// OSS type B
	RD5_HIGH;
	RD4_LOW;
    uint32_t pins;
    uint16_t addr;
	uint32_t bank = 1;
	unsigned char *bankPtr;
	bool rd5_high = true;	// 400/800 MMU

	BUS_CYCLE_VARS
	while (1)
	{
		// select the right SRAM block, based on the cartridge bank
		bankPtr = &cart_ram[0] + (4096*bank);
		// wait for phi2 high
		WAIT_PHI2_HIGH(pins);

        if (!(pins & S5_GPIO_MASK) && rd5_high)
        {   // s5 low
            SET_DATA_MODE_OUT;
            addr = pins & ADDR_GPIO_MASK;
			if (addr & 0x1000)
	            gpio_put_masked(DATA_GPIO_MASK, ((uint32_t)cart_ram[addr&0xFFF]) << 13);
			else
	            gpio_put_masked(DATA_GPIO_MASK, ((uint32_t)(*(bankPtr+addr))) << 13);
		}
        else if (!(pins & CCTL_GPIO_MASK))
        {   // CCTL low
            addr = pins & ADDR_GPIO_MASK;
			int a0 = addr & 1, a3 = addr & 8;
			if (a3 && !a0) { RD5_LOW; rd5_high = false; }
			else {
				RD5_HIGH;
				rd5_high = true;
				if (!a3 && !a0) bank = 1;
				else if (!a3 && a0) bank = 3;
				else if (a3 && a0) bank = 2;
			}
		}
        // wait for phi2 low
        WAIT_PHI2_LOW();
        SET_DATA_MODE_IN;
	}
}

void __ram_deferred_func(ENGINE(emulate_OSS_A))(char is034M) {
	// OSS type A (034M, 043M)
	RD5_HIGH;
	RD4_LOW;
    uint32_t pins;
    uint16_t addr;
	uint32_t bank = 0;
	unsigned char *bankPtr;
	bool rd5_high = true;	// 400/800 MMU

	BUS_CYCLE_VARS
	while (1)
	{
		// select the right SRAM block, based on the cartridge bank
		bankPtr = &cart_ram[0] + (4096*bank);
		// wait for phi2 high
		WAIT_PHI2_HIGH(pins);

        if (!(pins & S5_GPIO_MASK) && rd5_high)
        {   // s5 low
            SET_DATA_MODE_OUT;
            addr = pins & ADDR_GPIO_MASK;
			if (addr & 0x1000)
	            gpio_put_masked(DATA_GPIO_MASK, ((uint32_t)cart_ram[addr|0x2000]) << 13);	// 4k bank #3 always mapped to $Bxxx
			else
	            gpio_put_masked(DATA_GPIO_MASK, ((uint32_t)(*(bankPtr+addr))) << 13);
		}
        else if (!(pins & CCTL_GPIO_MASK))
        {   // CCTL low
            addr = pins & 0xF;
			if (addr & 0x8) { RD5_LOW; rd5_high = false; }
			else {
				RD5_HIGH; rd5_high = true;
				if (addr == 0x0) bank = 0;
				if (addr == 0x3 || addr == 0x7) bank = is034M ? 1 : 2;
				if (addr == 0x4) bank = is034M ? 2 : 1;
			}
		}
        // wait for phi2 low
        WAIT_PHI2_LOW();
        SET_DATA_MODE_IN;
	}
}

void __ram_deferred_func(ENGINE(emulate_megacart))(int size) {
	// 16k - 128k
	RD4_HIGH;
	RD5_HIGH;

    uint32_t pins, last;
    uint16_t addr;
    uint8_t data;
	uint32_t bank_mask = 0x00;
	if (size == 32) bank_mask = 0x1;
	else if (size == 64) bank_mask = 0x3;
	else if (size == 128) bank_mask = 0x7;

	bool rd4_high = true, rd5_high = true;	// 400/800 MMU

	unsigned char *ramPtr = &cart_ram[0];
	BUS_CYCLE_VARS
	while (1)
	{
		// wait for phi2 high
		WAIT_PHI2_HIGH(pins);

        if (!(pins & S4_GPIO_MASK) && rd4_high)
		{	// s4 low
            SET_DATA_MODE_OUT;
            addr = pins & ADDR_GPIO_MASK;
            gpio_put_masked(DATA_GPIO_MASK, ((uint32_t)(*(ramPtr+addr))) << 13);
			// wait for phi2 low
			WAIT_PHI2_LOW();
			SET_DATA_MODE_IN;
		}
        else if (!(pins & S5_GPIO_MASK) && rd5_high)
		{	// s5 low
            SET_DATA_MODE_OUT;
            addr = pins & ADDR_GPIO_MASK;
            gpio_put_masked(DATA_GPIO_MASK, ((uint32_t)(*(ramPtr+(addr|0x2000)))) << 13);
			// wait for phi2 low
			WAIT_PHI2_LOW();
			SET_DATA_MODE_IN;
		}
		else if (!(pins & CCTL_RW_GPIO_MASK))
		{	// CCTL low + write
            // read data bus on falling edge of phi2
            CAPTURE_WRITE(pins, last);
			data = (last & DATA_GPIO_MASK) >> 13;
			// new bank is the low n bits written to $D5xx
			int bank = data & bank_mask;
			ramPtr = &cart_ram[0] + 16384 * (bank&0x7);
			if (data & 0x80) {
				RD4_LOW; RD5_LOW;
				rd4_high = rd5_high = false;
			} else {
				RD4_HIGH; RD5_HIGH;
				rd4_high = rd5_high = true;
			}
		}
	}
}

void __ram_deferred_func(ENGINE(emulate_SIC))() {
	// 128k
	RD5_HIGH;
	RD4_LOW;

    uint32_t pins, last;
    uint16_t addr;
	uint8_t SIC_byte = 0;
	unsigned char *ramPtr = &cart_ram[0];
	bool rd4_high = false, rd5_high = true;	// 400/800 MMU

	BUS_CYCLE_VARS
	while (1)
	{
        // wait for phi2 high
		WAIT_PHI2_HIGH(pins);

        if (!(pins & S4_GPIO_MASK) && rd4_high)
        {   // s4 low
            SET_DATA_MODE_OUT;
            addr = pins & ADDR_GPIO_MASK;
            gpio_put_masked(DATA_GPIO_MASK, ((uint32_t)(*(ramPtr + addr))) << 13);
			// wait for phi2 low
			WAIT_PHI2_LOW();
			SET_DATA_MODE_IN;
        }
        else if (!(pins & S5_GPIO_MASK) && rd5_high)
        {   // s5 low
            SET_DATA_MODE_OUT;
            addr = pins & ADDR_GPIO_MASK;
            gpio_put_masked(DATA_GPIO_MASK, ((uint32_t)(*(ramPtr + (addr|0x2000)))) << 13);
			// wait for phi2 low
			WAIT_PHI2_LOW();
			SET_DATA_MODE_IN;
        }
        else if (!(pins & CCTL_GPIO_MASK))
        {   // CCTL low
            addr = pins & ADDR_GPIO_MASK;
			if ((addr & 0xE0) == 0)
			{
				if (pins & RW_GPIO_MASK)
				{   // read from $D5xx
		            SET_DATA_MODE_OUT;
					gpio_put_masked(DATA_GPIO_MASK, ((uint32_t)SIC_byte) << 13);
					// wait for phi2 low
					WAIT_PHI2_LOW();
					SET_DATA_MODE_IN;
				}
				else
				{	// write to $D5xx
					// read data bus on falling edge of phi2
					CAPTURE_WRITE(pins, last);
					SIC_byte = (last & DATA_GPIO_MASK) >> 13;
					// switch bank
					ramPtr = &cart_ram[0] + 16384 * (SIC_byte&0x7);
					if (SIC_byte & 0x40) { RD5_LOW; rd5_high = false; } else { RD5_HIGH; rd5_high = true; }
					if (SIC_byte & 0x20) { RD4_HIGH; rd4_high = true; } else { RD4_LOW; rd4_high = false; }
				}
			}
		}
	}
}

void __ram_deferred_func(ENGINE(emulate_SDX))(int size) {
	// 64k/128k
	RD5_HIGH;
	RD4_LOW;

	unsigned char *ramPtr = &cart_ram[0];
    uint32_t pins;
    uint16_t addr;
	bool rd5_high = true;	// 400/800 MMU

	BUS_CYCLE_VARS
	while (1)
	{
        // wait for phi2 high
		WAIT_PHI2_HIGH(pins);

        if (!(pins & S5_GPIO_MASK) && rd5_high)
        {   // s5 low
            SET_DATA_MODE_OUT;
            addr = pins & ADDR_GPIO_MASK;
            gpio_put_masked(DATA_GPIO_MASK, ((uint32_t)(*(ramPtr + addr))) << 13);
        }
        else if (!(pins & CCTL_GPIO_MASK))
        {   // CCTL low
            addr = pins & ADDR_GPIO_MASK;
			if ((addr & 0xF0) == 0xE0) {
				// 64k & 128k versions
				if (size == 64) ramPtr = &cart_ram[0]; else ramPtr = &cart_ram[65536];
				ramPtr += ((~addr) & 0x7) * 8192;
				if (addr & 0x8)
					{ RD5_LOW; rd5_high = false; }
				else
					{ RD5_HIGH; rd5_high = true; }
			}
			if (size == 128 && (addr & 0xF0) == 0xF0) {
				// 128k version only
				ramPtr = &cart_ram[0] + ((~addr) & 0x7) * 8192;
				if (addr & 0x8)
					{ RD5_LOW; rd5_high = false; }
				else
					{ RD5_HIGH; rd5_high = true; }
			}
		}
        // wait for phi2 low
        WAIT_PHI2_LOW();
        SET_DATA_MODE_IN;
	}
}

void __ram_deferred_func(ENGINE(emulate_diamond_express))(uint8_t cctlAddr) {
	// 64k
	RD5_HIGH;
	RD4_LOW;

	unsigned char *ramPtr = &cart_ram[0];
    uint32_t pins;
    uint16_t addr;
	bool rd5_high = true;	// 400/800 MMU

	BUS_CYCLE_VARS
	while (1)
	{
        // wait for phi2 high
		WAIT_PHI2_HIGH(pins);

        if (!(pins & S5_GPIO_MASK) && rd5_high)
        {   // s5 low
            SET_DATA_MODE_OUT;
            addr = pins & ADDR_GPIO_MASK;
            gpio_put_masked(DATA_GPIO_MASK, ((uint32_t)(*(ramPtr + addr))) << 13);
        }
        else if (!(pins & CCTL_GPIO_MASK))
        {   // CCTL low
            addr = pins & ADDR_GPIO_MASK;
			if ((addr & 0xF0) == cctlAddr) {
				ramPtr = &cart_ram[0] + ((~addr) & 0x7) * 8192;
				if (addr & 0x8)
					{ RD5_LOW; rd5_high = false; }
				else
					{ RD5_HIGH;  rd5_high = true; }
			}
		}
        // wait for phi2 low
        WAIT_PHI2_LOW();
        SET_DATA_MODE_IN;
	}
}

void __ram_deferred_func(ENGINE(emulate_blizzard))() {
	//16k
	RD4_HIGH;
	RD5_HIGH;
    uint32_t pins;
    uint16_t addr;
	bool rd4_high = true, rd5_high = true;	// 400/800 MMU

	BUS_CYCLE_VARS
	while (1)
	{
        // wait for phi2 high
		WAIT_PHI2_HIGH(pins);

        if (!(pins & S4_GPIO_MASK) && rd4_high)
        {   // s4 low
            SET_DATA_MODE_OUT;
            addr = pins & ADDR_GPIO_MASK;
            gpio_put_masked(DATA_GPIO_MASK, ((uint32_t)cart_ram[addr]) << 13);
		}
        else if (!(pins & S5_GPIO_MASK) && rd5_high)
        {   // s5 low
            SET_DATA_MODE_OUT;
            addr = pins & ADDR_GPIO_MASK;
            gpio_put_masked(DATA_GPIO_MASK, ((uint32_t)cart_ram[0x2000|addr]) << 13);
        }
        else if (!(pins & CCTL_GPIO_MASK))
        {   // CCTL low
			RD4_LOW; RD5_LOW;
			rd4_high = rd5_high = false;
		}
        // wait for phi2 low
        WAIT_PHI2_LOW();
        SET_DATA_MODE_IN;
	}
}

void __ram_deferred_func(ENGINE(emulate_turbosoft))(int size) {
	// 64k/128k
	RD4_LOW;
	RD5_HIGH;

    uint32_t bank = 0;
    unsigned char *bankPtr;
    uint32_t pins;
    uint16_t addr;
	bool rd5_high = true;	// 400/800 MMU

	uint32_t bank_mask = 0x00;
	if (size == 64) bank_mask = 0x7;
	else if (size == 128) bank_mask = 0xF;

	BUS_CYCLE_VARS
	while (1)
	{
        // select the right SRAM base, based on the cartridge bank
		bankPtr = &cart_ram[0] + (8192*bank);
		// wait for phi2 high
		WAIT_PHI2_HIGH(pins);

        if (!(pins & S5_GPIO_MASK) && rd5_high)
        {   // s5 low
            SET_DATA_MODE_OUT;
            addr = pins & ADDR_GPIO_MASK;
            gpio_put_masked(DATA_GPIO_MASK, ((uint32_t)(*(bankPtr + addr))) << 13);
        }
        else if (!(pins & CCTL_GPIO_MASK))
        {   // CCTL low
            addr = pins & ADDR_GPIO_MASK;
			bank = addr & bank_mask;
			if (addr & 0x10)
				{ RD5_LOW; rd5_high = false; }
			else
				{ RD5_HIGH; rd5_high = true; }
        }
        // wait for phi2 low
        WAIT_PHI2_LOW();
        SET_DATA_MODE_IN;
	}
}

void __ram_deferred_func(ENGINE(emulate_atrax))() {
	// 128k
	RD4_LOW;
	RD5_HIGH;

    uint32_t bank = 0;
    unsigned char *bankPtr;
    uint32_t pins, last;
    uint16_t addr;
    uint8_t data;
	bool rd5_high = true;	// 400/800 MMU

	BUS_CYCLE_VARS
	while (1)
	{
        // select the right SRAM base, based on the cartridge bank
		bankPtr = &cart_ram[0] + (8192*bank);
		// wait for phi2 high
		WAIT_PHI2_HIGH(pins);

        if (!(pins & S5_GPIO_MASK) && rd5_high)
        {   // s5 low
            SET_DATA_MODE_OUT;
            addr = pins & ADDR_GPIO_MASK;
            gpio_put_masked(DATA_GPIO_MASK, ((uint32_t)(*(bankPtr + addr))) << 13);
			// wait for phi2 low
			WAIT_PHI2_LOW();
			SET_DATA_MODE_IN;
        }
		else if (!(pins & CCTL_RW_GPIO_MASK))
		{	// CCTL low + write
            // read data bus on falling edge of phi2
            CAPTURE_WRITE(pins, last);
			data = (last & DATA_GPIO_MASK) >> 13;
			// new bank is the low 4 bits written to $D5xx
			bank = data & 0xF;
			if (data & 0x80)
				{ RD5_LOW; rd5_high = false; }
			else
				{ RD5_HIGH; rd5_high = true; }
        }
	}
}

void __ram_deferred_func(ENGINE(emulate_microcalc))() {
	// 32k
	RD4_LOW;
	RD5_HIGH;

    uint32_t bank = 0;
    unsigned char *bankPtr;
    uint32_t pins;
    uint16_t addr;
	bool rd5_high = true;	// 400/800 MMU

	BUS_CYCLE_VARS
	while (1)
	{
        // select the right SRAM base, based on the cartridge bank
		bankPtr = &cart_ram[0] + (8192*bank);
		// wait for phi2 high
		WAIT_PHI2_HIGH(pins);

        if (!(pins & S5_GPIO_MASK) && rd5_high)
        {   // s5 low
            SET_DATA_MODE_OUT;
            addr = pins & ADDR_GPIO_MASK;
            gpio_put_masked(DATA_GPIO_MASK, ((uint32_t)(*(bankPtr + addr))) << 13);
        }
        else if (!(pins & CCTL_GPIO_MASK))
        {   // CCTL low
			if (++bank == 5) bank = 0;	// not % 5: on the M0+ that calls a divide routine in flash
			if (bank == 4)	// disable
				{ RD5_LOW; rd5_high = false; }
			else
				{ RD5_HIGH; rd5_high = true; }
        }
        // wait for phi2 low
        WAIT_PHI2_LOW();
        SET_DATA_MODE_IN;
	}
}

void __ram_deferred_func(ENGINE(emulate_phoenix_8k))() {
    // 8k
    RD4_LOW;
    RD5_HIGH;

    uint32_t pins;
    uint16_t addr;
    bool rd5_high = true;	// 400/800 MMU

    BUS_CYCLE_VARS
    while (1)
    {
        // wait for phi2 high
        WAIT_PHI2_HIGH(pins);

        if (!(pins & S5_GPIO_MASK) && rd5_high)
        {   // s5 low
            SET_DATA_MODE_OUT;
            addr = pins & ADDR_GPIO_MASK;
            gpio_put_masked(DATA_GPIO_MASK, ((uint32_t)cart_ram[addr]) << 13);
        }
        else if (!(pins & CCTL_GPIO_MASK))
        {   // CCTL low
            RD5_LOW;
            rd5_high = false;
        }
        // wait for phi2 low
        WAIT_PHI2_LOW();
        SET_DATA_MODE_IN;
	}
}

void __ram_deferred_func(ENGINE(feed_XEX_loader))() {
	RD4_LOW;
	RD5_LOW;

    uint32_t pins, last;
    uint16_t addr;
    uint8_t data;
	
	uint32_t bank = 0;
	unsigned char *ramPtr = &cart_ram[0];
	BUS_CYCLE_VARS
	while (1)
	{
        // wait for phi2 high
		WAIT_PHI2_HIGH(pins);

        if (!(pins & CCTL_GPIO_MASK))
        {   // CCTL low
            if (pins & RW_GPIO_MASK)
            {   // atari is reading
                SET_DATA_MODE_OUT;
                addr = pins & ADDR_GPIO_MASK;
                gpio_put_masked(DATA_GPIO_MASK, ((uint32_t)(ramPtr[addr&0xFF])) << 13);
            }
			else
            {   // atari is writing
                addr = pins & 0xFF;
                // read data bus on falling edge of phi2
                CAPTURE_WRITE(pins, last);
				data = (last & DATA_GPIO_MASK) >> 13;
				if (addr == 0)
					bank = (bank&0xFF00) | data;
				else if (addr == 1)
					bank = (bank&0x00FF) | ((data<<8) & 0xFF00);
				ramPtr = &cart_ram[0] + 256 * (bank & 0x01FF);
			}
		}
        // wait for phi2 low
        WAIT_PHI2_LOW();
        SET_DATA_MODE_IN;
	}
}

/*
 * 400/800 ATR mode, core 1 (see "400/800 ATR mode" in atari_cart.c): the
 * boot ROM at $A000 while AW_SHOW says so (RD5 high), and the CCTL window
 * atr_win with its registers, without ever stopping, while core 0 reads and
 * writes the ATR. Work for a cycle that's not on the bus's critical path
 * (the data port's next byte) is done after PHI2 falls.
 * On a 400/800 S5 is decoded whether or not RD5 is high, so with the ROM
 * hidden S5 cycles belong to the RAM at $A000-$BFFF and are left alone.
 */
void __ram_deferred_func(ENGINE(emulate_atr400))() {
	RD4_LOW;
	RD5_HIGH;
	bool show = true;
	const uint8_t *rom = boot_rom;	// at $A000 while shown: this ROM, or the 400/800's BASIC
	uint32_t idx = 0;
	uint32_t pins, last;
	uint16_t addr;
	uint8_t data;
	BUS_CYCLE_VARS
	while (1)
	{
		WAIT_PHI2_HIGH(pins);

		if (!(pins & CCTL_GPIO_MASK))
		{	// CCTL low
			if (pins & RW_GPIO_MASK)
			{	// atari is reading
				SET_DATA_MODE_OUT;
				addr = pins & 0xFF;
				gpio_put_masked(DATA_GPIO_MASK, ((uint32_t)(atr_win[addr])) << 13);
				WAIT_PHI2_LOW();
				SET_DATA_MODE_IN;
				if (addr == AW_DATA)
					idx++;
			}
			else
			{	// atari is writing
				addr = pins & 0xFF;
				CAPTURE_WRITE(pins, last);
				data = (last & DATA_GPIO_MASK) >> 13;
				if (addr >= AW_REGS) {
					if (addr == AW_DATA)
						atr_buf[idx++ & (ATR_BUF_SIZE - 1)] = data;
					else if (addr == AW_GO) {
						atr_win[AW_GO] = 0;	// busy
						idx = 0;
						__dmb();
						atr_go_seq++;
						__sev();			// wake core 0
					}
					else if (addr == AW_SHOW) {	// 1: this ROM, 2: BASIC, 0: neither
						show = (data & 3) != 0;
						rom = (data & 2) && atr_basic_rom ? atr_basic_rom : boot_rom;
						if (show) RD5_HIGH; else RD5_LOW;
					}
					else if (addr == AW_REWIND)
						idx = 0;
					else if (addr < AW_SIG)
						atr_win[addr] = data;
				}
			}
			// the data port's byte for the next read
			atr_win[AW_DATA] = atr_buf[idx & (ATR_BUF_SIZE - 1)];
		}
		else if (!(pins & S5_GPIO_MASK) && show)
		{	// boot ROM (or BASIC) read
			SET_DATA_MODE_OUT;
			addr = pins & ADDR_GPIO_MASK;
			gpio_put_masked(DATA_GPIO_MASK, ((uint32_t)(rom[addr])) << 13);
			WAIT_PHI2_LOW();
			SET_DATA_MODE_IN;
		}
	}
}
