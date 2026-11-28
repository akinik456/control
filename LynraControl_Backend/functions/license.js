'use strict';

const {createPublicKey, verify} = require('node:crypto');

const publicKey = createPublicKey({
  key: {
    kty: 'EC',
    crv: 'P-256',
    x: Buffer.from(
      '2a96f80537da17e9e80ef235b12f275b07e6599ac07573be3e1305e2e7198e8f',
      'hex'
    ).toString('base64url'),
    y: Buffer.from(
      '81d0889d7297c8431c9c3dc0d4b6ed2751015d3686088828fb1410846093b2af',
      'hex'
    ).toString('base64url')
  },
  format: 'jwk'
});

function verifyWifiLicense(deviceId, activationCode) {
  if (typeof deviceId !== 'string' ||
      !/^[A-F0-9]{12}$/.test(deviceId)) {
    return false;
  }

  if (typeof activationCode !== 'string' ||
      !/^[A-Za-z0-9_-]{86}$/.test(activationCode)) {
    return false;
  }

  try {
    const signature = Buffer.from(
      activationCode,
      'base64url'
    );

    if (signature.length !== 64 ||
        signature.toString('base64url') !== activationCode) {
      return false;
    }

    const message = Buffer.from(
      `LYNRACONTROL|V1|${deviceId}|WIFI`,
      'utf8'
    );

    return verify(
      'sha256',
      message,
      {
        key: publicKey,
        dsaEncoding: 'ieee-p1363'
      },
      signature
    );

  } catch {
    return false;
  }
}

module.exports = {verifyWifiLicense};