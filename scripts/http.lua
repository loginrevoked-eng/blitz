return {
    portrule = function(port)
        return port == 80 or port == 8000 or port == 8080 or port == 8888
    end,

    action = function(target)
        local sock, err = tcp.connect(target.ip, target.port)
        if not sock then
            return "HTTP connect failed: " .. tostring(err)
        end

        local host = target.ip
        if target.port ~= 80 then
            host = host .. ":" .. tostring(target.port)
        end

        local sent, write_err = sock:write(
            "GET / HTTP/1.1\r\n" ..
            "Host: " .. host .. "\r\n" ..
            "Connection: close\r\n\r\n"
        )
        if not sent then
            sock:close()
            return "HTTP request failed: " .. tostring(write_err)
        end

        local response = ""
        while #response < 65536 and not response:find("\r\n\r\n", 1, true) do
            local chunk, read_err, read_code, partial = sock:read()
            if chunk then
                response = response .. chunk
            else
                if read_code == "TIMEOUT" and partial then
                    response = response .. partial
                elseif #response == 0 then
                    sock:close()
                    return "HTTP response read failed: " .. tostring(read_err)
                end
                break
            end
        end
        sock:close()

        local server = response:match("[\r\n][Ss][Ee][Rr][Vv][Ee][Rr]:[ \t]*([^\r\n]*)")
        if server then
            return "Server: " .. server
        end

        local status = response:match("^(HTTP/%d%.%d+ [^\r\n]+)")
        if status then
            return status .. " (Server header absent)"
        end
        return "No HTTP Server header received"
    end
}
