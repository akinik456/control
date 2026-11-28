'use strict';

const API_KEY = 'AIzaSyDTpjFpVEj1ZgWAipMOfkGPRnSOU_Q2sUE';

const USER_A = {
  email: 'test-a@example.com',
  password: '123456'
};

const USER_B = {
  email: 'test-b@example.com',
  password: '123456'
};

const BASE_URL =
  'https://us-central1-lynracontrol.cloudfunctions.net';

const RTDB_URL =
  'https://lynracontrol-default-rtdb.europe-west1.firebasedatabase.app';

const DEVICE_ID = '907069F8C1C4';

const PAIRING_CODE = '8GH5-TVEK-4UWW-KWUF';

async function signIn(user) {

  const response = await fetch(
    'https://identitytoolkit.googleapis.com/v1/' +
    'accounts:signInWithPassword?key=' + API_KEY,
    {
      method: 'POST',
      headers: {
        'Content-Type': 'application/json'
      },
      body: JSON.stringify({
        email: user.email,
        password: user.password,
        returnSecureToken: true
      })
    }
  );

  const data = await response.json();

  if (!response.ok) {
    throw new Error(
      data.error?.message || 'Authentication failed'
    );
  }

  return {
    uid: data.localId,
    token: data.idToken
  };
}

async function callFunction(name, user, body) {

  const response = await fetch(
    BASE_URL + '/' + name,
    {
      method: 'POST',
      headers: {
        'Content-Type': 'application/json',
        'Authorization': 'Bearer ' + user.token
      },
      body: JSON.stringify(body)
    }
  );

  const text = await response.text();

	let data;

	try {
		data = JSON.parse(text);
	} catch {
		data = text;
	}

	return {
		status: response.status,
		data
	};
}

async function main() {	

  const a = await signIn(USER_A);
  console.log('USER A AUTH OK:', a.uid);

  const b = await signIn(USER_B);
  console.log('USER B AUTH OK:', b.uid);

  if (a.uid === b.uid) {
    throw new Error('Users must be different');
  }

  console.log('AUTH TEST PASS');
	
	const invalid = await callFunction(
		'pairDevice',
		a,
		{
			pairingCode: 'INVALID'
		}
	);

	console.log('INVALID CODE:', invalid);

	if (invalid.status !== 400) {
		throw new Error('Invalid code test failed');
	}

	console.log('INVALID CODE TEST PASS');
	
	const pairA = await callFunction(
		'pairDevice',
		a,
		{
			pairingCode: PAIRING_CODE
		}
	);

	console.log('PAIR A:', pairA);

	if (pairA.status !== 200 ||
			pairA.data.ok !== true ||
			pairA.data.deviceId !== DEVICE_ID ||
			pairA.data.alreadyPaired !== true) {
		throw new Error('Pair A failed');
	}

	console.log('PAIR A TEST PASS');
	
}

main().catch(error => {
  console.error('FAIL:', error.message);
  process.exitCode = 1;
});