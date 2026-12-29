FROM gcc:13-bookworm@sha256:8b415224ed9c921155ad877fe7439d5437c0679915e383cc25c7d3ccc7590866

# The gcc:13-bookworm image already contains make and python3.  The image
# build needs no package downloads, so it works with the build network
# disabled.
WORKDIR /app
COPY repo/ /app/

RUN make clean \
    && make \
    && bash tests/run_public.sh \
    && make clean \
    && cp -a /app /opt/baseline

ENV LC_ALL=C.UTF-8
ENV LANG=C.UTF-8
