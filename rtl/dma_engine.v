// Byte-wise direct memory access engine.
// Register slave port (byte offsets): 0x00 SRC, 0x04 DST, 0x08 LEN,
//   0x0C CTRL   (bit0 start, bit1 irq enable),
//   0x10 STATUS (bit0 busy, bit1 done [w1c], bit2 error [w1c], bit3 irq line).
// Memory master port: valid/ready handshake, request held until ready.
// m_error is only meaningful in the cycle where m_ready is high.
module dma_engine (
    input  wire        clk,
    input  wire        resetn,

    input  wire        reg_wr_en,
    input  wire [4:0]  reg_addr,
    input  wire [31:0] reg_wdata,
    output reg  [31:0] reg_rdata,

    output wire        m_valid,
    input  wire        m_ready,
    output wire [31:0] m_addr,
    output wire [31:0] m_wdata,
    output wire [3:0]  m_wstrb,
    input  wire [31:0] m_rdata,
    input  wire        m_error,

    output wire        irq
);
    localparam [1:0] S_IDLE = 2'd0, S_RD = 2'd1, S_WR = 2'd2;
    localparam [4:0] R_SRC = 5'h00, R_DST = 5'h04, R_LEN = 5'h08,
                     R_CTRL = 5'h0C, R_STAT = 5'h10;

    reg [31:0] src_reg, dst_reg, len_reg;
    reg        irq_en, done_flag, err_flag;

    reg [1:0]  state;
    reg [31:0] src_ptr, dst_ptr, remaining;
    reg [7:0]  data_byte;

    wire busy = (state != S_IDLE);

    assign m_valid = (state == S_RD) || (state == S_WR);
    assign m_addr  = (state == S_RD) ? {src_ptr[31:2], 2'b00}
                                     : {dst_ptr[31:2], 2'b00};
    assign m_wstrb = (state == S_WR) ? (4'b0001 << dst_ptr[1:0]) : 4'b0000;
    assign m_wdata = {data_byte, data_byte, data_byte, data_byte};
    assign irq     = irq_en && done_flag;

    wire [7:0] rd_byte = m_rdata[{src_ptr[1:0], 3'b000} +: 8];

    always @(posedge clk or negedge resetn) begin
        if (!resetn) begin
            src_reg <= 32'd0; dst_reg <= 32'd0; len_reg <= 32'd0;
            irq_en <= 1'b0; done_flag <= 1'b0; err_flag <= 1'b0;
            state <= S_IDLE;
            src_ptr <= 32'd0; dst_ptr <= 32'd0; remaining <= 32'd0;
            data_byte <= 8'd0;
        end else begin
            // ---------- register writes ----------
            if (reg_wr_en) begin
                case (reg_addr)
                    R_SRC: src_reg <= reg_wdata;
                    R_DST: dst_reg <= reg_wdata;
                    R_LEN: len_reg <= reg_wdata;
                    R_CTRL: begin
                        irq_en <= reg_wdata[1];
                        if (reg_wdata[0]) begin
                            if (busy) begin
                                err_flag <= 1'b1;
                            end else begin
                                done_flag <= 1'b0;
                                if (len_reg == 32'd0) begin
                                    done_flag <= 1'b1;
                                end else begin
                                    src_ptr   <= src_reg;
                                    dst_ptr   <= dst_reg;
                                    remaining <= len_reg;
                                    state     <= S_RD;
                                end
                            end
                        end
                    end
                    R_STAT: begin
                        if (reg_wdata[1]) done_flag <= 1'b0;
                        if (reg_wdata[2]) err_flag  <= 1'b0;
                    end
                    default: ;
                endcase
            end

            // ---------- copy engine ----------
            case (state)
                S_RD: if (m_ready) begin
                    if (m_error) begin
                        err_flag <= 1'b1;
                        state    <= S_IDLE;
                    end else begin
                        data_byte <= rd_byte;
                        state     <= S_WR;
                    end
                end
                S_WR: if (m_ready) begin
                    if (m_error) begin
                        err_flag <= 1'b1;
                        state    <= S_IDLE;
                    end else begin
                        src_ptr   <= src_ptr + 32'd1;
                        dst_ptr   <= dst_ptr + 32'd1;
                        remaining <= remaining - 32'd1;
                        if (remaining == 32'd1) begin
                            state     <= S_IDLE;
                            done_flag <= 1'b1;
                        end else begin
                            state <= S_RD;
                        end
                    end
                end
                default: ;
            endcase
        end
    end

    always @(*) begin
        case (reg_addr)
            R_SRC:   reg_rdata = src_reg;
            R_DST:   reg_rdata = dst_reg;
            R_LEN:   reg_rdata = len_reg;
            R_CTRL:  reg_rdata = {30'b0, irq_en, 1'b0};
            R_STAT:  reg_rdata = {28'b0, irq, err_flag, done_flag, busy};
            default: reg_rdata = 32'b0;
        endcase
    end
endmodule
