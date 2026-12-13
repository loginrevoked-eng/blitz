local log_debug = logger.core_logger_debug
local log_info = logger.core_logger_info

local function portrule(port)
    return port == 6379
end

local function action(target)
    log_debug("Redis probe starting for %s:%d", target.ip, target.port)
    local sock, err = tcp.connect(target.ip, target.port)
    if not sock then
        log_debug("Redis connect to %s:%d failed: %s", target.ip, target.port, tostring(err))
        return "Redis connect failed: " .. tostring(err)
    end

    local sent, write_err = sock:write("*1\r\n$4\r\nPING\r\n")
    if not sent then
        sock:close()
        log_debug("Redis PING to %s:%d failed: %s", target.ip, target.port, tostring(write_err))
        return "Redis PING failed: " .. tostring(write_err)
    end

    local response, read_err, read_code, partial = sock:read()
    sock:close()
    if not response and read_code == "TIMEOUT" then response = partial end
    if not response then
        log_debug("Redis response from %s:%d failed: %s", target.ip, target.port, tostring(read_err))
        return "Redis response read failed: " .. tostring(read_err)
    end

    local line = response:match("([^\r\n]+)")
    if not line then
        log_debug("Redis %s:%d returned an empty response", target.ip, target.port)
        return "Redis returned an empty response"
    end

    log_info("Redis %s:%d response: %s", target.ip, target.port, line)
    return "Redis response: " .. line
end

return {portrule = portrule, action = action}
