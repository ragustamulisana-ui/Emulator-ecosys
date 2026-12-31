-- Column-major 4x4 matrix helpers (zero extra dependencies)
local M = {}

function M.identity(out)
    out = out or {}
    out[1],  out[2],  out[3],  out[4]  = 1, 0, 0, 0
    out[5],  out[6],  out[7],  out[8]  = 0, 1, 0, 0
    out[9],  out[10], out[11], out[12] = 0, 0, 1, 0
    out[13], out[14], out[15], out[16] = 0, 0, 0, 1
    return out
end

function M.trs(out, tx, ty, tz, yaw_rad, sx, sy, sz)
    local c = math.cos(yaw_rad or 0)
    local s = math.sin(yaw_rad or 0)
    sx = sx or 1
    sy = sy or sx
    sz = sz or sx
    out[1]  =  c * sx; out[2]  = 0;  out[3]  = -s * sx; out[4]  = 0
    out[5]  =  0;      out[6]  = sy; out[7]  =  0;      out[8]  = 0
    out[9]  =  s * sz; out[10] = 0;  out[11] =  c * sz; out[12] = 0
    out[13] =  tx;     out[14] = ty; out[15] =  tz;     out[16] = 1
    return out
end

function M.write_instance(buf, base, tx, ty, tz, yaw_rad, sx, sy, sz, r, g, b, a)
    local c = math.cos(yaw_rad)
    local s = math.sin(yaw_rad)
    buf[base + 0]  =  c * sx
    buf[base + 1]  =  0
    buf[base + 2]  = -s * sx
    buf[base + 3]  =  0
    buf[base + 4]  =  0
    buf[base + 5]  =  sy
    buf[base + 6]  =  0
    buf[base + 7]  =  0
    buf[base + 8]  =  s * sz
    buf[base + 9]  =  0
    buf[base + 10] =  c * sz
    buf[base + 11] =  0
    buf[base + 12] =  tx
    buf[base + 13] =  ty
    buf[base + 14] =  tz
    buf[base + 15] =  1
    buf[base + 16] =  r
    buf[base + 17] =  g
    buf[base + 18] =  b
    buf[base + 19] =  a
end

return M
