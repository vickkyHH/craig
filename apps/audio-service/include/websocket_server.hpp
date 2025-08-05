#pragma once

#include <websocketpp/config/asio_no_tls.hpp>
#include <websocketpp/server.hpp>
#include <nlohmann/json.hpp>
#include <thread>
#include <atomic>
#include <functional>
#include <set>
#include <mutex>

typedef websocketpp::server<websocketpp::config::asio> server;
typedef server::message_ptr message_ptr;
typedef websocketpp::connection_hdl connection_hdl;

class WebSocketServer {
public:
    WebSocketServer();
    ~WebSocketServer();

    bool initialize(int port = 8080);
    void start();
    void stop();
    
    // Message handling
    void setMessageHandler(std::function<void(const std::string&)> handler) {
        message_handler_ = handler;
    }
    
    void broadcastMessage(const nlohmann::json& message);
    void sendMessage(connection_hdl hdl, const nlohmann::json& message);
    
    // Connection management
    size_t getConnectionCount() const;
    bool isRunning() const { return running_.load(); }

private:
    server ws_server_;
    std::thread server_thread_;
    std::atomic<bool> running_{false};
    std::atomic<bool> should_stop_{false};
    
    int port_;
    std::function<void(const std::string&)> message_handler_;
    
    // Connection tracking
    std::set<connection_hdl, std::owner_less<connection_hdl>> connections_;
    mutable std::mutex connections_mutex_;
    
    // WebSocket event handlers
    void onOpen(connection_hdl hdl);
    void onClose(connection_hdl hdl);
    void onMessage(connection_hdl hdl, message_ptr msg);
    void onFail(connection_hdl hdl);
    
    // Server thread
    void serverWorker();
};