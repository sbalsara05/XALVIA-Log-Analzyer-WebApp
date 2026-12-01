import { initializeApp } from "firebase/app";
import {
  getAuth,
  browserLocalPersistence,
  setPersistence,
  GoogleAuthProvider,
  signInWithEmailAndPassword,
  signInWithPopup,
  signOut,
} from "firebase/auth";
import { setTokenGetter } from "./api/client";

const app = initializeApp({
  apiKey: import.meta.env.VITE_FIREBASE_API_KEY,
  authDomain: import.meta.env.VITE_FIREBASE_AUTH_DOMAIN,
  projectId: import.meta.env.VITE_FIREBASE_PROJECT_ID,
});

export const auth = getAuth(app);

// Stay logged in across page refreshes, same as admin_gui
export const authReady = setPersistence(auth, browserLocalPersistence).catch((err) => {
  console.error("Failed to set auth persistence:", err);
});

const googleProvider = new GoogleAuthProvider();

// Every gateway call now sends the logged-in user's token
setTokenGetter(async () => (auth.currentUser ? auth.currentUser.getIdToken() : null));

export const loginWithEmail = async (email: string, password: string) => {
  await authReady;
  return signInWithEmailAndPassword(auth, email, password);
};

export const loginWithGoogle = async () => {
  await authReady;
  return signInWithPopup(auth, googleProvider);
};

export const logout = () => signOut(auth);
