// Memory-mapped wrapper around uart_tx.
//   offset 0x0 : write = send a byte (ignored if busy)
//   offset 0x4 : read  = bit 0 is 1 when ready for another byte
module uart_mmio #(
    parameter CLKS_PER_BIT = 16
) (
    input  wire        clk,
    input  wire        resetn,
    input  wire        wr_en,     // one-cycle pulse: a write to this device
    input  wire [3:0]  offset,
    input  wire [7:0]  wdata,
    output reg  [31:0] rdata,
    output wire        tx
);
    wire tx_ready;
    wire tx_valid = wr_en && (offset == 4'h0) && tx_ready;

    uart_tx #(.CLKS_PER_BIT(CLKS_PER_BIT)) u_tx (
        .clk(clk), .rst_n(resetn),
        .data(wdata), .valid(tx_valid),
        .ready(tx_ready), .tx(tx)
    );

    always @(*) begin
        case (offset)
            4'h4:    rdata = {31'b0, tx_ready};
            default: rdata = 32'b0;
        endcase
    end
endmodule
