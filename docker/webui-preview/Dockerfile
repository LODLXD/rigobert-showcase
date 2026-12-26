FROM python:3.15-alpine@sha256:13776e2caf0d34b5e76aedb7cec8682d4912b694e2cfda15ec7391124c1d211b
RUN apk add --no-cache tzdata
WORKDIR /app
COPY main/webpage ./webpage
COPY docker/webui-preview/mock_server.py .
EXPOSE 8080
CMD ["python", "mock_server.py"]
