// Mini system-on-chip: PicoRV32 + DMA engine share a bus to 64 KiB RAM;
// the CPU also reaches the serial port, DMA registers and sim-control.
module soc_top #(
    parameter CLKS_PER_BIT = 16
) (
    input  wire        clk,
    input  wire        resetn,
    output wire        uart_tx_pin,
    output wire        trap,
    output reg         done,
    output reg  [31:0] exit_word,
    output reg         bus_error,       // the processor used an unmapped address
    output reg         dma_bus_error,   // the DMA engine used a forbidden address
    output wire        dma_irq
);
    // ---------------- processor (master 0) ----------------
    wire        mem_valid, mem_instr;
    wire        mem_ready;
    wire [31:0] mem_addr, mem_wdata;
    wire [3:0]  mem_wstrb;
    wire [31:0] mem_rdata;

    picorv32 #(
        .ENABLE_MUL(1), .ENABLE_DIV(1),
        .COMPRESSED_ISA(0), .ENABLE_IRQ(0),
        .PROGADDR_RESET(32'h0000_0000)
    ) cpu (
        .clk(clk), .resetn(resetn), .trap(trap),
        .mem_valid(mem_valid), .mem_instr(mem_instr), .mem_ready(mem_ready),
        .mem_addr(mem_addr), .mem_wdata(mem_wdata),
        .mem_wstrb(mem_wstrb), .mem_rdata(mem_rdata),
        .pcpi_wr(1'b0), .pcpi_rd(32'b0), .pcpi_wait(1'b0), .pcpi_ready(1'b0),
        .irq(32'b0)
    );

    // ---------------- DMA engine (master 1 + register slave) ----------------
    wire        dma_valid, dma_ready;
    wire [31:0] dma_addr, dma_wdata;
    wire [3:0]  dma_wstrb;
    wire [31:0] dma_resp_data;
    wire        dma_resp_err;
    wire [31:0] dma_reg_rdata;

    // ---------------- response register shared by both masters ----------------
    reg         resp_valid;     // a response is on the bus this cycle
    reg         resp_to_dma;    // 1: response belongs to the DMA, 0: to the CPU
    reg         resp_err;
    reg  [31:0] resp_data;
    reg         last_was_cpu;   // fairness: who was granted last

    assign mem_ready     = resp_valid && !resp_to_dma;
    assign mem_rdata     = resp_data;
    assign dma_ready     = resp_valid &&  resp_to_dma;
    assign dma_resp_data = resp_data;
    assign dma_resp_err  = resp_err;

    // ---------------- arbitration (round-robin) ----------------
    wire cpu_req    = mem_valid && !mem_ready;
    wire dma_req    = dma_valid && !dma_ready;
    wire can_accept = !resp_valid;
    wire grant_dma  = can_accept && dma_req && (!cpu_req || last_was_cpu);
    wire grant_cpu  = can_accept && cpu_req && !grant_dma;
    wire b_access   = grant_dma || grant_cpu;

    wire [31:0] b_addr  = grant_dma ? dma_addr  : mem_addr;
    wire [31:0] b_wdata = grant_dma ? dma_wdata : mem_wdata;
    wire [3:0]  b_wstrb = grant_dma ? dma_wstrb : mem_wstrb;
    wire        b_write = |b_wstrb;

    // ---------------- address decoding (4 KiB windows for devices) ----------------
    wire sel_ram  = (b_addr[31:16] == 16'h0000);
    wire sel_uart = (b_addr[31:12] == 20'h10000);
    wire sel_dma  = (b_addr[31:12] == 20'h10001);
    wire sel_sys  = (b_addr == 32'h0010_0000);

    // Day 11: a device sees only the offsets that exist. Before, the serial port
    // decoded 4 and the DMA engine 5 address bits, so their registers repeated
    // through the whole 4 KiB window (offset 0x20 was DMA SRC again). Other
    // offsets in a window now read as zero and ignore writes.
    wire uart_reg_hit = sel_uart && (b_addr[11:4] == 8'h00);    // 0x00-0x0F
    wire dma_reg_hit  = sel_dma  && (b_addr[11:5] == 7'h00);    // 0x00-0x1F

    // ---------------- RAM ----------------
    reg [31:0] ram [0:16383];
    initial $readmemh("build/soc_fw.hex", ram);
    wire [13:0] widx = b_addr[15:2];

    // ---------------- serial port (CPU only) ----------------
    wire [31:0] uart_rdata;
    uart_mmio #(.CLKS_PER_BIT(CLKS_PER_BIT)) uart (
        .clk(clk), .resetn(resetn),
        .wr_en(grant_cpu && uart_reg_hit && b_write),
        .offset(b_addr[3:0]),
        .wdata(b_wdata[7:0]),
        .rdata(uart_rdata),
        .tx(uart_tx_pin)
    );

    // ---------------- DMA engine instance ----------------
    dma_engine dma (
        .clk(clk), .resetn(resetn),
        .reg_wr_en(grant_cpu && dma_reg_hit && b_write),
        .reg_addr(b_addr[4:0]),
        .reg_wdata(b_wdata),
        .reg_rdata(dma_reg_rdata),
        .m_valid(dma_valid), .m_ready(dma_ready),
        .m_addr(dma_addr), .m_wdata(dma_wdata), .m_wstrb(dma_wstrb),
        .m_rdata(dma_resp_data), .m_error(dma_resp_err),
        .irq(dma_irq)
    );

    // ---------------- bus response: one cycle after the grant ----------------
    always @(posedge clk) begin
        if (!resetn) begin
            resp_valid    <= 1'b0;
            resp_to_dma   <= 1'b0;
            resp_err      <= 1'b0;
            resp_data     <= 32'b0;
            last_was_cpu  <= 1'b0;
            done          <= 1'b0;
            exit_word     <= 32'b0;
            bus_error     <= 1'b0;
            dma_bus_error <= 1'b0;
        end else begin
            resp_valid <= 1'b0;
            if (b_access) begin
                resp_valid   <= 1'b1;
                resp_to_dma  <= grant_dma;
                resp_err     <= 1'b0;
                resp_data    <= 32'b0;
                last_was_cpu <= grant_cpu;
                if (sel_ram) begin
                    resp_data <= ram[widx];
                    if (b_wstrb[0]) ram[widx][ 7: 0] <= b_wdata[ 7: 0];
                    if (b_wstrb[1]) ram[widx][15: 8] <= b_wdata[15: 8];
                    if (b_wstrb[2]) ram[widx][23:16] <= b_wdata[23:16];
                    if (b_wstrb[3]) ram[widx][31:24] <= b_wdata[31:24];
                end else if (grant_dma) begin
                    resp_err      <= 1'b1;      // the DMA may only use RAM
                    dma_bus_error <= 1'b1;
                end else if (sel_uart) begin
                    resp_data <= uart_reg_hit ? uart_rdata : 32'b0;
                end else if (sel_dma) begin
                    resp_data <= dma_reg_hit ? dma_reg_rdata : 32'b0;
                end else if (sel_sys) begin
                    if (b_write) begin
                        done      <= 1'b1;
                        exit_word <= b_wdata;
                    end
                end else begin
                    bus_error <= 1'b1;          // the CPU used an unmapped address
                end
            end
        end
    end
endmodule
