local log_debug = logger.core_logger_debug
local log_info = logger.core_logger_info

local function portrule(port)
    return port == 21
end

local function action(target)
    log_debug("FTP probe starting for %s:%d", target.ip, target.port)
    local sock, err = tcp.connect(target.ip, target.port)
    if not sock then
        log_debug("FTP connect to %s:%d failed: %s", target.ip, target.port, tostring(err))
        return "FTP connect failed: " .. tostring(err)
    end

    local banner, read_err, read_code, partial = sock:read()
    sock:close()
    if not banner and read_code == "TIMEOUT" then banner = partial end
    if not banner then
        log_debug("FTP greeting from %s:%d failed: %s", target.ip, target.port, tostring(read_err))
        return "FTP greeting read failed: " .. tostring(read_err)
    end

    local line = banner:match("([^\r\n]+)")
    if not line then
        log_debug("FTP %s:%d sent an empty greeting", target.ip, target.port)
        return "FTP sent an empty greeting"
    end

    log_info("FTP %s:%d greeting: %s", target.ip, target.port, line)
    return "FTP greeting: " .. line
end

return {portrule = portrule, action = action}
