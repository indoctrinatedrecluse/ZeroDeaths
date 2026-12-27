// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.
//
// Structured `tracing` + OpenTelemetry instrumentation for `zd-resolve`.
// Strictly writes logs to stderr so stdout remains clean JSON protocol output.

use opentelemetry::trace::TracerProvider as _;
use opentelemetry_sdk::trace::SdkTracerProvider;
use tracing_subscriber::layer::SubscriberExt;
use tracing_subscriber::util::SubscriberInitExt;
use tracing_subscriber::EnvFilter;

pub struct TelemetryGuard {
    provider: Option<SdkTracerProvider>,
}

impl Drop for TelemetryGuard {
    fn drop(&mut self) {
        if let Some(provider) = self.provider.take() {
            let _ = provider.shutdown();
        }
    }
}

pub fn init(service_name: &'static str) -> TelemetryGuard {
    let default_level = if std::env::var("ZD_TRACE").is_ok_and(|v| v == "1") {
        "info"
    } else {
        "warn"
    };
    let filter = EnvFilter::try_from_default_env().unwrap_or_else(|_| EnvFilter::new(default_level));
    let use_json = std::env::var("ZD_LOG_FORMAT")
        .is_ok_and(|v| v.eq_ignore_ascii_case("json"));
    let otel_enabled = std::env::var("ZD_OTEL").is_ok_and(|v| v == "1");

    let provider = if otel_enabled {
        let p = SdkTracerProvider::builder().build();
        let tracer = p.tracer(service_name);
        let otel_layer = tracing_opentelemetry::layer().with_tracer(tracer);
        if use_json {
            let fmt_layer = tracing_subscriber::fmt::layer()
                .json()
                .with_writer(std::io::stderr);
            let _ = tracing_subscriber::registry()
                .with(filter)
                .with(otel_layer)
                .with(fmt_layer)
                .try_init();
        } else {
            let fmt_layer = tracing_subscriber::fmt::layer()
                .compact()
                .with_writer(std::io::stderr);
            let _ = tracing_subscriber::registry()
                .with(filter)
                .with(otel_layer)
                .with(fmt_layer)
                .try_init();
        }
        Some(p)
    } else {
        if use_json {
            let fmt_layer = tracing_subscriber::fmt::layer()
                .json()
                .with_writer(std::io::stderr);
            let _ = tracing_subscriber::registry()
                .with(filter)
                .with(fmt_layer)
                .try_init();
        } else {
            let fmt_layer = tracing_subscriber::fmt::layer()
                .compact()
                .with_writer(std::io::stderr);
            let _ = tracing_subscriber::registry()
                .with(filter)
                .with(fmt_layer)
                .try_init();
        }
        None
    };

    TelemetryGuard { provider }
}
