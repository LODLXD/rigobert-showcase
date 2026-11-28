FROM python:3.15-alpine@sha256:0f9552bb28711333da16915ec146f5e6bb44a7fdac9ced15dc17c2e0206346dd
RUN apk add --no-cache tzdata
WORKDIR /app
COPY main/webpage ./webpage
COPY docker/webui-preview/mock_server.py .
EXPOSE 8080
CMD ["python", "mock_server.py"]
