local log_debug = logger.core_logger_debug
local log_info = logger.core_logger_info

local function portrule(port)
    return port == 80 or port == 8000 or port == 8080 or port == 8888
end

local cgi_paths = {
    "/cgi-bin/dnscfg.cgi",
    "/dnscfg.cgi"
}

local function probe_path(target, host, path)
    local sock, err = tcp.connect(target.ip, target.port)
    if not sock then
        log_debug("CGI connect to %s:%d%s failed: %s", target.ip, target.port, path, tostring(err))
        return path .. ": connect failed (" .. tostring(err) .. ")"
    end

    local req = "GET " .. path .. " HTTP/1.1\r\nHost: " .. host .. "\r\nConnection: close\r\n\r\n"
    local sent, write_err = sock:write(req)
    if not sent then
        sock:close()
        log_debug("CGI write to %s:%d%s failed: %s", target.ip, target.port, path, tostring(write_err))
        return path .. ": write failed (" .. tostring(write_err) .. ")"
    end

    local response = ""
    while #response < 16384 and not response:find("\r\n", 1, true) do
        local chunk, read_err, read_code, partial = sock:read()
        if chunk then
            response = response .. chunk
        else
            if read_code == "TIMEOUT" and partial then
                response = response .. partial
            elseif #response == 0 then
                sock:close()
                log_debug("CGI read from %s:%d%s failed: %s", target.ip, target.port, path, tostring(read_err))
                return path .. ": read failed (" .. tostring(read_err) .. ")"
            end
            break
        end
    end
    sock:close()

    local code, status = response:match("^HTTP/%d%.%d+%s+((200)[%s\r\n]?[^\r\n]*)")
    if not status then
        code, status = response:match("^HTTP/%d%.%d+%s+((403)[%s\r\n]?[^\r\n]*)")
    end

    if status then
        status = status:gsub("%s+$", "")
        log_info("CGI %s:%d%s -> %s", target.ip, target.port, path, status)
        return path .. " -> " .. status
    end

    local raw_status = response:match("^HTTP/%d%.%d+%s+([0-9]+[^\r\n]*)")
    if raw_status then
        log_debug("CGI %s:%d%s -> %s (not 200/403)", target.ip, target.port, path, raw_status)
        return path .. " -> " .. raw_status
    end

    log_debug("CGI %s:%d%s returned non-HTTP or empty response", target.ip, target.port, path)
    return path .. ": no HTTP status"
end

local function action(target)
    local host = target.ip
    if target.port ~= 80 then
        host = host .. ":" .. tostring(target.port)
    end

    local results = {}
    for _, path in ipairs(cgi_paths) do
        results[#results + 1] = probe_path(target, host, path)
    end
    return table.concat(results, " | ")
end

return {portrule = portrule, action = action}